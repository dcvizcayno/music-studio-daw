#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrFlanger.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace ms::dsp;

namespace
{
    constexpr double kTwoPi = 6.28318530717958647692;

    float rmsOf (const std::vector<float>& buf, size_t start = 0)
    {
        double sum = 0.0;
        const size_t n = buf.size() > start ? buf.size() - start : 0;
        for (size_t i = start; i < buf.size(); ++i)
            sum += static_cast<double> (buf[i]) * static_cast<double> (buf[i]);
        return n > 0 ? static_cast<float> (std::sqrt (sum / static_cast<double> (n))) : 0.0f;
    }
}

TEST_CASE ("Mr Flanger is registered at 0-sample latency with valid specs and presets", "[dsp][mrFlanger]")
{
    CHECK (effectTypeFromString ("mrFlanger") == EffectType::mrFlanger);
    CHECK (std::string (toString (EffectType::mrFlanger)) == "mrFlanger");
    CHECK (std::string (displayName (EffectType::mrFlanger)) == "Mr Flanger");

    auto fx = createEffect (EffectType::mrFlanger);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);

    const auto& specs = paramSpecs (EffectType::mrFlanger);
    REQUIRE (specs.size() == 8);
    for (const auto& s : specs)
    {
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    const auto& presets = builtInPresets (EffectType::mrFlanger);
    CHECK (presets.size() >= 4);
    for (const auto& p : presets)
        for (const auto& [id, val] : p.params)
        {
            const int idx = paramIndex (EffectType::mrFlanger, id);
            REQUIRE (idx >= 0);
            CHECK (val >= specs[static_cast<size_t> (idx)].min);
            CHECK (val <= specs[static_cast<size_t> (idx)].max);
        }
}

TEST_CASE ("Mr Flanger Mix=0% is bit-transparent dry identity and deterministic across reset (SYS-03)", "[dsp][mrFlanger]")
{
    auto fx = createEffect (EffectType::mrFlanger);
    fx->prepare (48000.0, 512);
    fx->setParam (mrFlanger::mixIndex, 0.0f);
    fx->setParam (mrFlanger::feedbackIndex, 0.85f);

    const int n = 4096;
    std::vector<float> dryL (static_cast<size_t> (n)), dryR (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
    {
        dryL[static_cast<size_t> (i)] = 0.5f * std::sin (static_cast<float> (kTwoPi * 330.0 * i / 48000.0));
        dryR[static_cast<size_t> (i)] = 0.4f * std::cos (static_cast<float> (kTwoPi * 520.0 * i / 48000.0));
    }

    auto l = dryL, r = dryR;
    fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

    float maxDiff = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        maxDiff = std::max (maxDiff, std::fabs (l[static_cast<size_t> (i)] - dryL[static_cast<size_t> (i)]));
        maxDiff = std::max (maxDiff, std::fabs (r[static_cast<size_t> (i)] - dryR[static_cast<size_t> (i)]));
    }
    CHECK (maxDiff == 0.0f);

    // Determinism at 50% mix with bipolar feedback
    fx->setParam (mrFlanger::mixIndex, 0.5f);
    fx->setParam (mrFlanger::feedbackIndex, -0.75f);
    fx->reset();
    auto aL = dryL, aR = dryR;
    fx->process (aL.data(), aR.data(), n, nullptr, nullptr, 120.0);

    fx->reset();
    auto bL = dryL, bR = dryR;
    fx->process (bL.data(), bR.data(), n, nullptr, nullptr, 120.0);

    CHECK (aL == bL);
    CHECK (aR == bR);
}

TEST_CASE ("Mr Flanger bipolar feedback stability, stereo phase separation, tempo sync and NaN safety", "[dsp][mrFlanger]")
{
    // Bipolar feedback stability at extremes (+95% and -95%)
    for (const float fb : { 0.95f, -0.95f })
    {
        auto fx = createEffect (EffectType::mrFlanger);
        fx->prepare (48000.0, 512);
        fx->setParam (mrFlanger::feedbackIndex, fb);
        fx->setParam (mrFlanger::mixIndex, 0.5f);
        fx->setParam (mrFlanger::depthIndex, 0.8f);

        const int n = 48000;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.8f * std::sin (static_cast<float> (kTwoPi * 440.0 * i / 48000.0));

        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        float peak = 0.0f;
        double dc = 0.0;
        for (int i = 0; i < n; ++i)
        {
            REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
            REQUIRE (std::isfinite (r[static_cast<size_t> (i)]));
            peak = std::max (peak, std::max (std::fabs (l[static_cast<size_t> (i)]), std::fabs (r[static_cast<size_t> (i)])));
            dc += l[static_cast<size_t> (i)];
        }
        CHECK (peak < 4.0f);
        CHECK (std::fabs (dc / static_cast<double> (n)) < 0.02);
    }

    // Stereo phase offset (0 deg keeps mono identical, 180 deg creates stereo difference)
    {
        auto fx = createEffect (EffectType::mrFlanger);
        fx->prepare (48000.0, 512);
        fx->setParam (mrFlanger::mixIndex, 0.5f);
        fx->setParam (mrFlanger::rateIndex, 1.5f);
        fx->setParam (mrFlanger::depthIndex, 0.8f);

        const int n = 12000;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.5f * std::sin (static_cast<float> (kTwoPi * 800.0 * i / 48000.0));

        fx->setParam (mrFlanger::phaseIndex, 0.0f);
        fx->reset();
        auto l0 = l, r0 = r;
        fx->process (l0.data(), r0.data(), n, nullptr, nullptr, 120.0);
        std::vector<float> diff0 (static_cast<size_t> (n));
        for (size_t i = 0; i < diff0.size(); ++i) diff0[i] = l0[i] - r0[i];
        CHECK (rmsOf (diff0) < 1.0e-6f);

        fx->setParam (mrFlanger::phaseIndex, 180.0f);
        fx->reset();
        auto l180 = l, r180 = r;
        fx->process (l180.data(), r180.data(), n, nullptr, nullptr, 120.0);
        std::vector<float> diff180 (static_cast<size_t> (n));
        for (size_t i = 0; i < diff180.size(); ++i) diff180[i] = l180[i] - r180[i];
        CHECK (rmsOf (diff180, 512) > 0.02f);
    }

    // Tempo sync computes expected LFO frequency from BPM (1 bar at 120 BPM = 2.0 s => 0.5 Hz)
    {
        auto fx = createEffect (EffectType::mrFlanger);
        fx->prepare (48000.0, 512);
        fx->setParam (mrFlanger::syncIndex, 1.0f);
        fx->setParam (mrFlanger::syncRateIndex, 6.0f);   // 1 bar = 4 beats
        std::vector<float> l (256, 0.0f), r (256, 0.0f);
        fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        const auto tel = mrFlanger::readTelemetry (*fx);
        CHECK (tel.rateHz == Catch::Approx (0.5f).margin (0.01f));
    }

    // NaN resilience across sample rates
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto fx = createEffect (EffectType::mrFlanger);
        fx->prepare (sr, 512);
        std::vector<float> l (512, 0.25f), r (512, -0.25f);
        l[10] = std::numeric_limits<float>::quiet_NaN();
        r[20] = std::numeric_limits<float>::infinity();
        fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
        for (int i = 0; i < 512; ++i)
        {
            CHECK (std::isfinite (l[static_cast<size_t> (i)]));
            CHECK (std::isfinite (r[static_cast<size_t> (i)]));
        }
    }
}
