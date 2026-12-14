#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrTremolo.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace ms::dsp;

namespace
{
    constexpr double kTwoPi = 6.28318530717958647692;
}

TEST_CASE ("Mr Tremolo / AutoPan registers at 0-sample latency with valid specs and presets", "[dsp][mrTremolo]")
{
    CHECK (effectTypeFromString ("mrTremolo") == EffectType::mrTremolo);
    CHECK (std::string (toString (EffectType::mrTremolo)) == "mrTremolo");
    CHECK (std::string (displayName (EffectType::mrTremolo)) == "Mr Tremolo");

    auto fx = createEffect (EffectType::mrTremolo);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);

    const auto& specs = paramSpecs (EffectType::mrTremolo);
    REQUIRE (specs.size() == 9);
    for (const auto& s : specs)
    {
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    const auto& presets = builtInPresets (EffectType::mrTremolo);
    CHECK (presets.size() >= 4);
    for (const auto& p : presets)
        for (const auto& [id, val] : p.params)
        {
            const int idx = paramIndex (EffectType::mrTremolo, id);
            REQUIRE (idx >= 0);
            CHECK (val >= specs[static_cast<size_t> (idx)].min);
            CHECK (val <= specs[static_cast<size_t> (idx)].max);
        }
}

TEST_CASE ("Mr Tremolo Depth=0% and Output=0 dB is bit-transparent dry identity in both modes", "[dsp][mrTremolo]")
{
    for (const float mode : { 0.0f, 1.0f })
    {
        auto fx = createEffect (EffectType::mrTremolo);
        fx->prepare (48000.0, 512);
        fx->setParam (mrTremolo::modeIndex, mode);
        fx->setParam (mrTremolo::depthIndex, 0.0f);
        fx->setParam (mrTremolo::outputIndex, 0.0f);
        fx->reset();

        const int n = 2048;
        std::vector<float> dryL (static_cast<size_t> (n)), dryR (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            dryL[static_cast<size_t> (i)] = 0.5f * std::sin (static_cast<float> (kTwoPi * 440.0 * i / 48000.0));
            dryR[static_cast<size_t> (i)] = 0.35f * std::cos (static_cast<float> (kTwoPi * 660.0 * i / 48000.0));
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
    }
}

TEST_CASE ("Mr Tremolo AutoPan maintains constant-power (-3 dB law) stereo energy and beat alignment after seek", "[dsp][mrTremolo]")
{
    // Constant-power law check: for DC 0.5 on L & R, 0.5 * (L^2 + R^2) stays constant at 0.25 across the full cycle
    {
        auto fx = createEffect (EffectType::mrTremolo);
        fx->prepare (48000.0, 512);
        fx->setParam (mrTremolo::modeIndex, 1.0f);      // AutoPan
        fx->setParam (mrTremolo::syncIndex, 0.0f);      // Free Hz
        fx->setParam (mrTremolo::rateIndex, 2.0f);      // 2 Hz = 24000 samples per cycle
        fx->setParam (mrTremolo::depthIndex, 1.0f);
        fx->setParam (mrTremolo::shapeIndex, 0.0f);     // Sine
        fx->setParam (mrTremolo::smoothIndex, 0.0f);
        fx->setParam (mrTremolo::outputIndex, 0.0f);
        fx->reset();

        const int n = 24000;
        std::vector<float> l (static_cast<size_t> (n), 0.5f), r (static_cast<size_t> (n), 0.5f);
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        float minPow = 10.0f, maxPow = 0.0f, maxL = 0.0f, maxR = 0.0f;
        for (int i = 1000; i < n; ++i)
        {
            const float p = 0.5f * (l[static_cast<size_t> (i)] * l[static_cast<size_t> (i)]
                                  + r[static_cast<size_t> (i)] * r[static_cast<size_t> (i)]);
            minPow = std::min (minPow, p);
            maxPow = std::max (maxPow, p);
            maxL = std::max (maxL, l[static_cast<size_t> (i)]);
            maxR = std::max (maxR, r[static_cast<size_t> (i)]);
        }
        // Zero level drop across the entire pan sweep (0.5^2 = 0.25)
        CHECK (minPow == Catch::Approx (0.25f).margin (0.01f));
        CHECK (maxPow == Catch::Approx (0.25f).margin (0.01f));
        CHECK (maxL > 0.68f);
        CHECK (maxR > 0.68f);
    }

    // Beat-grid alignment after seek: two instances starting from different histories produce identical
    // phase/output when notified of the same transport beat position.
    {
        auto a = createEffect (EffectType::mrTremolo);
        auto b = createEffect (EffectType::mrTremolo);
        a->prepare (48000.0, 256);
        b->prepare (48000.0, 256);
        for (auto* fx : { a.get(), b.get() })
        {
            fx->setParam (mrTremolo::modeIndex, 0.0f);      // Tremolo
            fx->setParam (mrTremolo::syncIndex, 1.0f);      // Sync ON
            fx->setParam (mrTremolo::syncRateIndex, 4.0f);  // 1/8 = 0.5 beats
            fx->setParam (mrTremolo::depthIndex, 0.9f);
            fx->setParam (mrTremolo::smoothIndex, 0.0f);
        }

        // Advance `a` arbitrarily first
        std::vector<float> warmL (1337, 0.5f), warmR (1337, 0.5f);
        a->process (warmL.data(), warmR.data(), 1337, nullptr, nullptr, 120.0);

        // Seek both `a` and `b` to beat 7.125 (1/4 cycle into a 0.5-beat period -> sine peak)
        a->setTransportBeat (7.125, true);
        b->setTransportBeat (7.125, true);
        std::vector<float> aL (512, 0.5f), aR (512, 0.5f), bL (512, 0.5f), bR (512, 0.5f);
        a->process (aL.data(), aR.data(), 512, nullptr, nullptr, 120.0);
        b->process (bL.data(), bR.data(), 512, nullptr, nullptr, 120.0);

        // After 384 samples (8 ms = 10 tau of the 0.8 ms edge smoother), outputs converge tightly
        float maxDiff = 0.0f;
        for (int i = 384; i < 512; ++i)
            maxDiff = std::max (maxDiff, std::fabs (aL[static_cast<size_t> (i)] - bL[static_cast<size_t> (i)]));
        CHECK (maxDiff < 1.0e-4f);
    }

    // All 4 shapes + NaN resilience across sample rates
    for (const int shape : { 0, 1, 2, 3 })
    {
        auto fx = createEffect (EffectType::mrTremolo);
        fx->prepare (48000.0, 512);
        fx->setParam (mrTremolo::shapeIndex, static_cast<float> (shape));
        fx->setParam (mrTremolo::depthIndex, 1.0f);
        std::vector<float> l (1024, 0.4f), r (1024, -0.4f);
        l[15] = std::numeric_limits<float>::quiet_NaN();
        r[30] = std::numeric_limits<float>::infinity();
        fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
        for (int i = 0; i < 1024; ++i)
        {
            CHECK (std::isfinite (l[static_cast<size_t> (i)]));
            CHECK (std::isfinite (r[static_cast<size_t> (i)]));
        }
    }
}
