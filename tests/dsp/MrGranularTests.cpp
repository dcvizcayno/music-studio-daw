#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrGranular.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace ms::dsp;
namespace gr = ms::dsp::granular;

namespace
{
    constexpr double twoPi = 6.28318530717958647692;

    void fillVowel (std::vector<float>& l, std::vector<float>& r, double sr)
    {
        for (size_t i = 0; i < l.size(); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float v = static_cast<float> (
                0.42 * std::sin (twoPi * 220.0 * t)
                + 0.24 * std::sin (twoPi * 660.0 * t)
                + 0.14 * std::sin (twoPi * 1100.0 * t));
            l[i] = v;
            r[i] = v * 0.92f;
        }
    }

    void runBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int block = 256)
    {
        const int total = static_cast<int> (l.size());
        for (int pos = 0; pos < total; pos += block)
        {
            const int n = std::min (block, total - pos);
            fx.process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, 120.0);
        }
    }
}

TEST_CASE ("F13 Live Granular Texture: freeze held vowel, mute input, persist and compare two bit-identical exports", "[dsp][granular][f13]")
{
    REQUIRE (effectTypeFromString ("mrGranular") == EffectType::mrGranular);
    REQUIRE (std::string (toString (EffectType::mrGranular)) == "mrGranular");
    REQUIRE (std::string (displayName (EffectType::mrGranular)) == "Mr Granular");
    REQUIRE (builtInPresets (EffectType::mrGranular).size() == 6);

    constexpr double sr = 48000.0;
    auto fx = createEffect (EffectType::mrGranular);
    REQUIRE (fx != nullptr);
    fx->prepare (sr, 512);
    fx->setParam (gr::pHold, 0.0f);
    fx->setParam (gr::pGrainMs, 95.0f);
    fx->setParam (gr::pDensity, 14.0f);
    fx->setParam (gr::pPitch, 5.0f);
    fx->setParam (gr::pPosition, 35.0f);
    fx->setParam (gr::pSpread, 60.0f);
    fx->setParam (gr::pMix, 100.0f);
    fx->setParam (gr::pSeed, 2026.0f);
    fx->reset();

    // 1. Feed 1.2 s of a sung vowel into the ring buffer, then freeze (HOLD = 1).
    {
        std::vector<float> l (static_cast<size_t> (sr * 1.2)), r (static_cast<size_t> (sr * 1.2));
        fillVowel (l, r, sr);
        runBlocks (*fx, l, r, 256);
    }

    fx->setParam (gr::pHold, 1.0f);
    // Process one muted block to latch and publish the frozen capture.
    {
        std::vector<float> muteL (4096, 0.0f), muteR (4096, 0.0f);
        runBlocks (*fx, muteL, muteR, 256);
        float peak = 0.0f;
        for (float v : muteL) peak = std::max (peak, std::fabs (v));
        CHECK (peak > 0.05f);   // Frozen vowel keeps sounding even with muted input!
    }

    const auto tel = gr::telemetry (*fx);
    CHECK (tel.holding);
    CHECK (tel.hasCapture);
    CHECK_FALSE (tel.captureMissing);
    CHECK (tel.activeVoices <= gr::maxVoices);

    // 2. Persist the held capture explicitly and verify two fresh exports with identical capture + seed match bit-for-bit!
    const std::string savedState = fx->saveState();
    REQUIRE (! savedState.empty());
    REQUIRE (savedState.rfind ("MSGRAN1|", 0) == 0);

    auto renderReopenedExport = [&savedState, sr] (float seedVal)
    {
        auto inst = createEffect (EffectType::mrGranular);
        inst->prepare (sr, 512);
        inst->setParam (gr::pHold, 1.0f);
        inst->setParam (gr::pGrainMs, 95.0f);
        inst->setParam (gr::pDensity, 14.0f);
        inst->setParam (gr::pPitch, 5.0f);
        inst->setParam (gr::pPosition, 35.0f);
        inst->setParam (gr::pSpread, 60.0f);
        inst->setParam (gr::pMix, 100.0f);
        inst->setParam (gr::pSeed, seedVal);
        inst->loadState (savedState);
        inst->reset();

        // Completely muted live input during the entire export!
        std::vector<float> outL (static_cast<size_t> (sr * 1.0), 0.0f);
        std::vector<float> outR (static_cast<size_t> (sr * 1.0), 0.0f);
        runBlocks (*inst, outL, outR, 256);
        return std::pair { outL, outR };
    };

    const auto [exp1L, exp1R] = renderReopenedExport (2026.0f);
    const auto [exp2L, exp2R] = renderReopenedExport (2026.0f);
    const auto [expDiffL, expDiffR] = renderReopenedExport (7777.0f);

    float maxSameDiff = 0.0f;
    float maxDiffSeed = 0.0f;
    float peakOut = 0.0f;
    for (size_t i = 0; i < exp1L.size(); ++i)
    {
        REQUIRE (std::isfinite (exp1L[i]));
        REQUIRE (std::isfinite (exp1R[i]));
        peakOut = std::max (peakOut, std::fabs (exp1L[i]));
        maxSameDiff = std::max (maxSameDiff, std::fabs (exp1L[i] - exp2L[i]));
        maxSameDiff = std::max (maxSameDiff, std::fabs (exp1R[i] - exp2R[i]));
        maxDiffSeed = std::max (maxDiffSeed, std::fabs (exp1L[i] - expDiffL[i]));
    }
    CHECK (peakOut > 0.05f);       // Reopened held capture sounds cleanly without live input
    CHECK (maxSameDiff == 0.0f);   // Bit-identical across repeated exports with identical capture + seed!
    CHECK (maxDiffSeed > 0.02f);   // Distinct saved seed changes grain scatter deterministically

    // 3. Reopening a 48 kHz capture into a 96 kHz session still works cleanly with finite output.
    {
        auto inst96 = createEffect (EffectType::mrGranular);
        inst96->prepare (96000.0, 512);
        inst96->setParam (gr::pHold, 1.0f);
        inst96->setParam (gr::pMix, 100.0f);
        inst96->loadState (savedState);
        inst96->reset();
        std::vector<float> l96 (24000, 0.0f), r96 (24000, 0.0f);
        runBlocks (*inst96, l96, r96, 512);
        float p96 = 0.0f;
        for (float v : l96) { REQUIRE (std::isfinite (v)); p96 = std::max (p96, std::fabs (v)); }
        CHECK (p96 > 0.05f);
    }
}

TEST_CASE ("F13 Live Granular Texture: buffer wrap, long playback, transport restart, parameter extremes and capture-missing state", "[dsp][granular][f13]")
{
    // 1. Explicit capture-missing indicator when Hold is active with no capture
    {
        auto fx = createEffect (EffectType::mrGranular);
        fx->prepare (48000.0, 256);
        fx->setParam (gr::pHold, 1.0f);
        fx->setParam (gr::pMix, 100.0f);
        fx->loadState ("");
        fx->reset();

        std::vector<float> l (1024, 0.0f), r (1024, 0.0f);
        runBlocks (*fx, l, r, 256);
        const auto t = gr::telemetry (*fx);
        CHECK (t.holding);
        CHECK_FALSE (t.hasCapture);
        CHECK (t.captureMissing);
        float pk = 0.0f;
        for (float v : l) pk = std::max (pk, std::fabs (v));
        CHECK (pk == 0.0f);
    }

    // 2. Buffer wrap & long continuous playback (10 s > 5x 2.0 s ring capacity) + bounded voices
    {
        constexpr double sr = 44100.0;
        auto fx = createEffect (EffectType::mrGranular);
        fx->prepare (sr, 512);
        fx->setParam (gr::pHold, 0.0f);
        fx->setParam (gr::pGrainMs, 400.0f);   // max grain size
        fx->setParam (gr::pDensity, 40.0f);    // max density -> tests strict voice cap <= 16
        fx->setParam (gr::pPitch, 24.0f);      // +2 octaves extreme
        fx->setParam (gr::pPosition, 100.0f);  // oldest edge
        fx->setParam (gr::pSpread, 100.0f);    // max spread
        fx->setParam (gr::pMix, 100.0f);
        fx->reset();

        std::vector<float> blkL (512), blkR (512);
        const int blocks = static_cast<int> ((sr * 10.0) / 512.0);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                const double t = static_cast<double> (b * 512 + i) / sr;
                blkL[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (twoPi * 330.0 * t));
                blkR[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (twoPi * 331.0 * t));
            }
            fx->process (blkL.data(), blkR.data(), 512, nullptr, nullptr, 120.0);
            for (int i = 0; i < 512; ++i)
            {
                REQUIRE (std::isfinite (blkL[static_cast<size_t> (i)]));
                REQUIRE (std::isfinite (blkR[static_cast<size_t> (i)]));
                REQUIRE (std::fabs (blkL[static_cast<size_t> (i)]) <= 1.05f);
            }
            REQUIRE (gr::telemetry (*fx).activeVoices <= gr::maxVoices);
        }

        // Low extremes (-24 st, 15 ms, 1 Hz density, 0% pos, 0% spread)
        fx->setParam (gr::pGrainMs, 15.0f);
        fx->setParam (gr::pDensity, 1.0f);
        fx->setParam (gr::pPitch, -24.0f);
        fx->setParam (gr::pPosition, 0.0f);
        fx->setParam (gr::pSpread, 0.0f);
        fx->process (blkL.data(), blkR.data(), 512, nullptr, nullptr, 120.0);
        for (float v : blkL) REQUIRE (std::isfinite (v));

        // 3. Transport restart (reset in live mode clears ring cleanly to silence)
        fx->reset();
        std::vector<float> zL (2048, 0.0f), zR (2048, 0.0f);
        runBlocks (*fx, zL, zR, 256);
        float resetPk = 0.0f;
        for (float v : zL) resetPk = std::max (resetPk, std::fabs (v));
        CHECK (resetPk == 0.0f);
    }
}
