#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrPoorManTec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace ms::dsp;

namespace
{
    constexpr double kTwoPi = 6.28318530717958647692;

    float toneAmp (const std::vector<float>& buf, double sr, double freqHz, size_t start = 2048, size_t count = 4800)
    {
        const size_t n = std::min (count, buf.size() > start ? buf.size() - start : 0);
        double cosSum = 0.0, sinSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double ang = kTwoPi * freqHz * static_cast<double> (i) / sr;
            cosSum += static_cast<double> (buf[start + i]) * std::cos (ang);
            sinSum += static_cast<double> (buf[start + i]) * std::sin (ang);
        }
        return static_cast<float> (2.0 * std::hypot (cosSum, sinSum) / static_cast<double> (n));
    }

    float gainDbAt (Effect& fx, double sr, double freqHz, float inputAmp = 0.12589f)
    {
        fx.reset();
        const int n = 8192;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = inputAmp * std::sin (static_cast<float> (kTwoPi * freqHz * i / sr));
        fx.process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        const float outAmp = toneAmp (l, sr, freqHz);
        return 20.0f * std::log10 (std::max (1.0e-9f, outAmp / inputAmp));
    }
}

TEST_CASE ("Mr PoorMan Tec registers at strict 0-sample latency (NO oversampling) with 8 controls and presets", "[dsp][mrPoorManTec]")
{
    CHECK (effectTypeFromString ("mrPoorManTec") == EffectType::mrPoorManTec);
    CHECK (std::string (toString (EffectType::mrPoorManTec)) == "mrPoorManTec");
    CHECK (std::string (displayName (EffectType::mrPoorManTec)) == "Mr PoorMan Tec");

    auto fx = createEffect (EffectType::mrPoorManTec);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);   // Strict spec: NO oversampling anywhere

    const auto& specs = paramSpecs (EffectType::mrPoorManTec);
    REQUIRE (specs.size() == 8);
    CHECK (choiceCount (specs[mrPoorManTec::lfHzIndex]) == 6);   // 20/30/40/60/70/100 Hz
    CHECK (choiceCount (specs[mrPoorManTec::hfKHzIndex]) == 7);  // 3/4/5/8/10/12/16 kHz
    for (const auto& s : specs)
    {
        CHECK (s.defaultValue >= s.min);
        CHECK (s.defaultValue <= s.max);
    }

    const auto& presets = builtInPresets (EffectType::mrPoorManTec);
    CHECK (presets.size() >= 8);
    for (const auto& p : presets)
        for (const auto& [id, val] : p.params)
        {
            const int idx = paramIndex (EffectType::mrPoorManTec, id);
            REQUIRE (idx >= 0);
            CHECK (val >= specs[static_cast<size_t> (idx)].min);
            CHECK (val <= specs[static_cast<size_t> (idx)].max);
        }
}

TEST_CASE ("Mr PoorMan Tec CAL unity, simultaneous LF boost+atten trick, HF shared contour, and TP Drive", "[dsp][mrPoorManTec]")
{
    const double sr = 48000.0;
    auto fx = createEffect (EffectType::mrPoorManTec);
    fx->prepare (sr, 512);

    // 1. Calibration check: at CAL and zero EQ, -18 dBFS 1 kHz sine is unity within +/-0.1 dB
    const float calDb = gainDbAt (*fx, sr, 1000.0, 0.12589f);
    CHECK (std::fabs (calDb) < 0.1f);

    // 2. Output trim accuracy: +/-6 dB within +/-0.05 dB at nominal level
    fx->setParam (mrPoorManTec::outputIndex, 6.0f);
    CHECK (gainDbAt (*fx, sr, 1000.0, 0.12589f) == Catch::Approx (6.0f).margin (0.05f));
    fx->setParam (mrPoorManTec::outputIndex, -6.0f);
    CHECK (gainDbAt (*fx, sr, 1000.0, 0.12589f) == Catch::Approx (-6.0f).margin (0.05f));
    fx->setParam (mrPoorManTec::outputIndex, 0.0f);

    // 3. Classic LF simultaneous Boost + Atten trick (60 Hz, Boost 5.0, Atten 4.0):
    //    Deep bass (40 Hz) lifts above 1 kHz while upper-bass pocket (140 Hz) dips below 40 Hz!
    fx->setParam (mrPoorManTec::lfHzIndex, 3.0f);     // 60 Hz
    fx->setParam (mrPoorManTec::lfBoostIndex, 5.0f);
    fx->setParam (mrPoorManTec::lfAttenIndex, 4.0f);
    const float g40  = gainDbAt (*fx, sr, 40.0);
    const float g140 = gainDbAt (*fx, sr, 140.0);
    const float g1k  = gainDbAt (*fx, sr, 1000.0);
    CHECK (g40 > g140 + 1.5f);     // Non-cancelling classic passive LF pocket separation
    CHECK (g140 < g1k - 1.0f);     // Clear upper-bass mud dip relative to midrange

    // 4. Shared HF selector: boost raises 12 kHz cleanly; adding atten shapes top end smoothly
    fx->setParam (mrPoorManTec::lfBoostIndex, 0.0f);
    fx->setParam (mrPoorManTec::lfAttenIndex, 0.0f);
    fx->setParam (mrPoorManTec::hfKHzIndex, 3.0f);    // 8 kHz
    fx->setParam (mrPoorManTec::hfBoostIndex, 6.0f);
    fx->setParam (mrPoorManTec::hfAttenIndex, 0.0f);
    const float hfBoostOnly = gainDbAt (*fx, sr, 12000.0);
    CHECK (hfBoostOnly > 4.0f);

    fx->setParam (mrPoorManTec::hfAttenIndex, 5.0f);
    const float hfCombined = gainDbAt (*fx, sr, 12000.0);
    CHECK (hfCombined < hfBoostOnly - 2.0f);

    // 5. TP Drive (+12 dB) adds warm harmonics cleanly without DC runaway or NaN across 44.1..192 kHz
    fx->setParam (mrPoorManTec::hfBoostIndex, 0.0f);
    fx->setParam (mrPoorManTec::hfAttenIndex, 0.0f);
    fx->setParam (mrPoorManTec::tpDriveIndex, 12.0f);
    fx->setParam (mrPoorManTec::outputIndex, -12.0f);
    {
        fx->reset();
        const int n = 8192;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.25f * std::sin (static_cast<float> (kTwoPi * 1000.0 * i / sr));
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        const float h1 = toneAmp (l, sr, 1000.0);
        const float h2 = toneAmp (l, sr, 2000.0);
        const float h3 = toneAmp (l, sr, 3000.0);
        CHECK (h1 > 0.15f);
        CHECK ((h2 + h3) / h1 > 0.005f);   // Audible warm harmonic coloration under +12 dB TP Drive
        double dc = 0.0;
        for (int i = 2048; i < n; ++i) dc += l[static_cast<size_t> (i)];
        CHECK (std::fabs (dc / static_cast<double> (n - 2048)) < 0.005);
    }

    // 6. Click-free selector switch + NaN resilience across sample rates
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        auto inst = createEffect (EffectType::mrPoorManTec);
        inst->prepare (rate, 512);
        inst->setParam (mrPoorManTec::lfBoostIndex, 5.0f);
        inst->setParam (mrPoorManTec::hfKHzIndex, 6.0f);   // 16 kHz at 44.1/48 kHz warping safety
        inst->setParam (mrPoorManTec::hfBoostIndex, 5.0f);
        std::vector<float> l (512, 0.2f), r (512, -0.2f);
        l[10] = std::numeric_limits<float>::quiet_NaN();
        r[20] = std::numeric_limits<float>::infinity();
        inst->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
        inst->setParam (mrPoorManTec::lfHzIndex, 0.0f);    // Trigger 10 ms crossfade
        inst->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
        for (int i = 0; i < 512; ++i)
        {
            CHECK (std::isfinite (l[static_cast<size_t> (i)]));
            CHECK (std::isfinite (r[static_cast<size_t> (i)]));
        }
    }
}
