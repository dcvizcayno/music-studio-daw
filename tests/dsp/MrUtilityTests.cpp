#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrUtility.h>

#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    void runInBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int blockSize = 256)
    {
        const int n = static_cast<int> (l.size());
        for (int pos = 0; pos < n; pos += blockSize)
        {
            const int chunk = std::min (blockSize, n - pos);
            fx.process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
    }
}

TEST_CASE ("Mr Utility neutral passthrough is bit-transparent with 0 latency", "[dsp][mrUtility]")
{
    auto fx = createEffect (EffectType::mrUtility);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);
    REQUIRE (toString (EffectType::mrUtility) == std::string ("mrUtility"));
    REQUIRE (displayName (EffectType::mrUtility) == std::string ("Mr Utility"));
    REQUIRE (effectTypeFromString ("mrUtility") == EffectType::mrUtility);
    REQUIRE_FALSE (supportsSidechain (EffectType::mrUtility));

    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        fx->prepare (sr, 512);
        const int n = 4096;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            l[static_cast<size_t> (i)] = 0.5f * std::sin (2.0f * std::numbers::pi_v<float> * 440.0f * static_cast<float> (i) / static_cast<float> (sr));
            r[static_cast<size_t> (i)] = 0.35f * std::cos (2.0f * std::numbers::pi_v<float> * 660.0f * static_cast<float> (i) / static_cast<float> (sr));
        }
        const auto refL = l;
        const auto refR = r;
        runInBlocks (*fx, l, r);

        float maxDiff = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            maxDiff = std::max (maxDiff, std::fabs (l[static_cast<size_t> (i)] - refL[static_cast<size_t> (i)]));
            maxDiff = std::max (maxDiff, std::fabs (r[static_cast<size_t> (i)] - refR[static_cast<size_t> (i)]));
        }
        REQUIRE (maxDiff == 0.0f);
    }
}

TEST_CASE ("Mr Utility trim, width, mono, balance, polarity and swap", "[dsp][mrUtility]")
{
    auto fx = createEffect (EffectType::mrUtility);
    fx->prepare (48000.0, 256);

    SECTION ("Trim +6 dB and -12 dB")
    {
        fx->setParam (mrUtility::gainDbIndex, 6.0f);
        std::vector<float> l (4096, 0.25f), r (4096, -0.25f);
        runInBlocks (*fx, l, r);
        const float expected = 0.25f * std::pow (10.0f, 6.0f / 20.0f);
        REQUIRE (l.back() == Approx (expected).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (-expected).margin (1.0e-4f));

        fx->setParam (mrUtility::gainDbIndex, -12.0f);
        std::fill (l.begin(), l.end(), 0.5f);
        std::fill (r.begin(), r.end(), 0.5f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.5f * std::pow (10.0f, -12.0f / 20.0f)).margin (1.0e-4f));
    }

    SECTION ("Stereo width 0% mono, 200% wide, and mono toggle override")
    {
        // Input L = 0.8, R = 0.2 -> Mid = 0.5, Side = 0.3
        fx->setParam (mrUtility::widthIndex, 0.0f);
        std::vector<float> l (4096, 0.8f), r (4096, 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.5f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.5f).margin (1.0e-4f));

        // 200% doubles side -> L = 0.5 + 0.6 = 1.1, R = 0.5 - 0.6 = -0.1 (mid stays 0.5)
        fx->setParam (mrUtility::widthIndex, 2.0f);
        std::fill (l.begin(), l.end(), 0.8f);
        std::fill (r.begin(), r.end(), 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (1.1f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (-0.1f).margin (1.0e-4f));
        REQUIRE (0.5f * (l.back() + r.back()) == Approx (0.5f).margin (1.0e-4f));

        // Mono toggle overrides width = 200%
        fx->setParam (mrUtility::monoIndex, 1.0f);
        std::fill (l.begin(), l.end(), 0.8f);
        std::fill (r.begin(), r.end(), 0.2f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.5f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.5f).margin (1.0e-4f));
    }

    SECTION ("Balance attenuates opposite channel without boosting unity")
    {
        fx->setParam (mrUtility::balanceIndex, -1.0f);
        std::vector<float> l (4096, 0.6f), r (4096, 0.6f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.6f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.0f).margin (1.0e-4f));

        fx->setParam (mrUtility::balanceIndex, 1.0f);
        std::fill (l.begin(), l.end(), 0.6f);
        std::fill (r.begin(), r.end(), 0.6f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (0.0f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.6f).margin (1.0e-4f));
    }

    SECTION ("Independent polarity invert is click-free and accurate")
    {
        std::vector<float> l (1024, 0.5f), r (1024, 0.5f);
        runInBlocks (*fx, l, r);   // prime glides at neutral

        fx->setParam (mrUtility::invertLIndex, 1.0f);
        std::fill (l.begin(), l.end(), 0.5f);
        std::fill (r.begin(), r.end(), 0.5f);
        fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);

        // First sample must not jump instantaneously from +0.5 to -0.5
        float maxStep = 0.0f;
        for (size_t i = 1; i < l.size(); ++i)
            maxStep = std::max (maxStep, std::fabs (l[i] - l[i - 1]));
        REQUIRE (maxStep < 0.05f);

        // Settles to -0.5 on L and stays +0.5 on R
        std::vector<float> l2 (4096, 0.5f), r2 (4096, 0.5f);
        runInBlocks (*fx, l2, r2);
        REQUIRE (l2.back() == Approx (-0.5f).margin (1.0e-4f));
        REQUIRE (r2.back() == Approx (0.5f).margin (1.0e-4f));
    }

    SECTION ("Swap L/R swaps channels cleanly")
    {
        fx->setParam (mrUtility::swapLRIndex, 1.0f);
        std::vector<float> l (4096, 0.7f), r (4096, -0.3f);
        runInBlocks (*fx, l, r);
        REQUIRE (l.back() == Approx (-0.3f).margin (1.0e-4f));
        REQUIRE (r.back() == Approx (0.7f).margin (1.0e-4f));
    }
}

TEST_CASE ("Mr Utility phase correlation meter and NaN safety", "[dsp][mrUtility]")
{
    auto fx = createEffect (EffectType::mrUtility);
    fx->prepare (48000.0, 256);

    const int n = 48000;   // 1.0 s (>6x 150 ms EMA)
    std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
    for (int i = 0; i < n; ++i)
    {
        const float ph = 2.0f * std::numbers::pi_v<float> * 200.0f * static_cast<float> (i) / 48000.0f;
        l[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
        r[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
    }
    runInBlocks (*fx, l, r);
    REQUIRE (mrUtility::hasSignal (*fx));
    REQUIRE (mrUtility::correlation (*fx) == Approx (1.0f).margin (0.02f));

    // Invert R -> correlation drops to -1.0
    fx->setParam (mrUtility::invertRIndex, 1.0f);
    for (int i = 0; i < n; ++i)
    {
        const float ph = 2.0f * std::numbers::pi_v<float> * 200.0f * static_cast<float> (i) / 48000.0f;
        l[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
        r[static_cast<size_t> (i)] = 0.4f * std::sin (ph);
    }
    runInBlocks (*fx, l, r);
    REQUIRE (mrUtility::hasSignal (*fx));
    REQUIRE (mrUtility::correlation (*fx) == Approx (-1.0f).margin (0.05f));

    // Reset + silence clears signal flag
    fx->reset();
    std::fill (l.begin(), l.end(), 0.0f);
    std::fill (r.begin(), r.end(), 0.0f);
    runInBlocks (*fx, l, r);
    REQUIRE_FALSE (mrUtility::hasSignal (*fx));
    REQUIRE (mrUtility::correlation (*fx) == Approx (0.0f));

    // NaN / Inf sanitization
    std::vector<float> badL { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 0.25f };
    std::vector<float> badR { -std::numeric_limits<float>::infinity(), 0.25f, std::numeric_limits<float>::quiet_NaN() };
    fx->process (badL.data(), badR.data(), 3, nullptr, nullptr, 120.0);
    for (int i = 0; i < 3; ++i)
    {
        REQUIRE (std::isfinite (badL[static_cast<size_t> (i)]));
        REQUIRE (std::isfinite (badR[static_cast<size_t> (i)]));
    }

    // Presets valid
    const auto& presets = builtInPresets (EffectType::mrUtility);
    REQUIRE (presets.size() >= 6);
    for (const auto& p : presets)
        REQUIRE (valuesFor (EffectType::mrUtility, p).size() == paramSpecs (EffectType::mrUtility).size());
}
