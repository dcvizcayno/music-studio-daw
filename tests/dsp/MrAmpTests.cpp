#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrAmp.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace ms::dsp;

namespace
{
    constexpr double kTwoPi = 6.28318530717958647692;

    float rmsOf (const std::vector<float>& buf, size_t start = 512)
    {
        double sum = 0.0;
        const size_t n = buf.size() > start ? buf.size() - start : 0;
        for (size_t i = start; i < buf.size(); ++i)
            sum += static_cast<double> (buf[i]) * static_cast<double> (buf[i]);
        return n > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (n))) : 0.0f;
    }

    /** Goertzel magnitude at target frequency (in linear amplitude). */
    float toneAmp (const std::vector<float>& buf, double sr, double freqHz, size_t start = 1024)
    {
        const size_t n = buf.size() - start;
        double cosSum = 0.0, sinSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double ang = kTwoPi * freqHz * static_cast<double> (i) / sr;
            cosSum += static_cast<double> (buf[start + i]) * std::cos (ang);
            sinSum += static_cast<double> (buf[start + i]) * std::sin (ang);
        }
        return static_cast<float> (2.0 * std::hypot (cosSum, sinSum) / static_cast<double> (n));
    }
}

TEST_CASE ("Mr Amp registers with 16-sample 4x OS APDC, 0-sample 1x mode, and valid presets", "[dsp][mrAmp]")
{
    CHECK (effectTypeFromString ("mrAmp") == EffectType::mrAmp);
    CHECK (std::string (toString (EffectType::mrAmp)) == "mrAmp");
    CHECK (std::string (displayName (EffectType::mrAmp)) == "Mr Amp");

    auto fx = createEffect (EffectType::mrAmp);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 16);

    fx->setParam (mrAmp::oversampleIndex, 0.0f);
    CHECK (fx->latencySamples() == 0);

    const auto& specs = paramSpecs (EffectType::mrAmp);
    REQUIRE (specs.size() == 11);
    for (const auto& s : specs)
    {
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    const auto& presets = builtInPresets (EffectType::mrAmp);
    CHECK (presets.size() >= 5);
    for (const auto& p : presets)
        for (const auto& [id, val] : p.params)
        {
            const int idx = paramIndex (EffectType::mrAmp, id);
            REQUIRE (idx >= 0);
            CHECK (val >= specs[static_cast<size_t> (idx)].min);
            CHECK (val <= specs[static_cast<size_t> (idx)].max);
        }
}

TEST_CASE ("Mr Amp voicings generate harmonics cleanly, cab rolls off HF fizz, and Cab Bypass leaves amp active", "[dsp][mrAmp]")
{
    const double sr = 48000.0;
    const int n = 8192;
    std::vector<float> dry (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        dry[static_cast<size_t> (i)] = 0.25f * std::sin (static_cast<float> (kTwoPi * 330.0 * i / sr));

    // Driven voicing generates rich harmonics while staying DC-free
    {
        auto fx = createEffect (EffectType::mrAmp);
        fx->prepare (sr, 512);
        fx->setParam (mrAmp::modeIndex, 2.0f);        // Driven
        fx->setParam (mrAmp::driveIndex, 0.85f);
        fx->setParam (mrAmp::cabBypassIndex, 1.0f);   // Inspect raw amp stage

        auto l = dry, r = dry;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        const float h1 = toneAmp (l, sr, 330.0);
        const float h2 = toneAmp (l, sr, 660.0);
        const float h3 = toneAmp (l, sr, 990.0);
        CHECK (h1 > 0.05f);
        CHECK ((h2 + h3) / std::max (1.0e-5f, h1) > 0.15f);

        // Zero DC accumulation despite asymmetric triode clipping
        double dc = 0.0;
        for (int i = 2048; i < n; ++i) dc += l[static_cast<size_t> (i)];
        CHECK (std::fabs (dc / static_cast<double> (n - 2048)) < 0.01);
    }

    // Cabinet filter attenuates 10 kHz harshness sharply compared to Cab Bypass
    {
        std::vector<float> hf (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            hf[static_cast<size_t> (i)] = 0.2f * std::sin (static_cast<float> (kTwoPi * 10000.0 * i / sr));

        auto fx = createEffect (EffectType::mrAmp);
        fx->prepare (sr, 512);
        fx->setParam (mrAmp::modeIndex, 0.0f);
        fx->setParam (mrAmp::driveIndex, 0.1f);
        fx->setParam (mrAmp::cabModelIndex, 0.0f);
        fx->setParam (mrAmp::cabBypassIndex, 0.0f);
        auto lCab = hf, rCab = hf;
        fx->process (lCab.data(), rCab.data(), n, nullptr, nullptr, 120.0);

        fx->reset();
        fx->setParam (mrAmp::cabBypassIndex, 1.0f);
        auto lByp = hf, rByp = hf;
        fx->process (lByp.data(), rByp.data(), n, nullptr, nullptr, 120.0);

        const float rmsCab = rmsOf (lCab);
        const float rmsByp = rmsOf (lByp);
        CHECK (rmsByp > 0.05f);
        CHECK (rmsCab < rmsByp * 0.25f);   // > 12 dB speaker paper-cone rolloff at 10 kHz
    }
}

TEST_CASE ("Mr Amp 4x oversampling suppresses fold-back aliasing and handles NaN across sample rates", "[dsp][mrAmp]")
{
    const double sr = 48000.0;
    const int n = 8192;
    std::vector<float> highTone (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
        highTone[static_cast<size_t> (i)] = 0.4f * std::sin (static_cast<float> (kTwoPi * 14000.0 * i / sr));

    // At 48 kHz, 3rd harmonic of 14 kHz = 42 kHz folds back to 6 kHz without oversampling
    auto measureAlias6k = [&] (bool useOs)
    {
        auto fx = createEffect (EffectType::mrAmp);
        fx->prepare (sr, 512);
        fx->setParam (mrAmp::modeIndex, 2.0f);
        fx->setParam (mrAmp::driveIndex, 0.9f);
        fx->setParam (mrAmp::cabBypassIndex, 1.0f);
        fx->setParam (mrAmp::oversampleIndex, useOs ? 1.0f : 0.0f);
        auto l = highTone, r = highTone;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        return toneAmp (l, sr, 6000.0);
    };

    const float alias1x = measureAlias6k (false);
    const float alias4x = measureAlias6k (true);
    CHECK (alias4x < alias1x * 0.1f);   // > 20 dB lower 6 kHz fold-back aliasing with 4x OS

    // NaN resilience across sample rates
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::mrAmp);
        fx->prepare (rate, 512);
        std::vector<float> l (512, 0.2f), r (512, -0.2f);
        l[12] = std::numeric_limits<float>::quiet_NaN();
        r[24] = std::numeric_limits<float>::infinity();
        fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
        for (int i = 0; i < 512; ++i)
        {
            CHECK (std::isfinite (l[static_cast<size_t> (i)]));
            CHECK (std::isfinite (r[static_cast<size_t> (i)]));
        }
    }
}
