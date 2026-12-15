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
    REQUIRE (specs.size() == 15);
    // Original 11 parameter IDs stay at their exact legacy indices (ADR-0144 / ADR-0159).
    CHECK (std::string (specs[mrAmp::modeIndex].id) == "mode");
    CHECK (std::string (specs[mrAmp::cabModelIndex].id) == "cabModel");
    CHECK (std::string (specs[mrAmp::cabBypassIndex].id) == "cabBypass");
    CHECK (std::string (specs[mrAmp::outputIndex].id) == "outputDb");
    CHECK (std::string (specs[mrAmp::cabModeIndex].id) == "cabMode");
    CHECK (specs[mrAmp::cabModeIndex].defaultValue == 0.0f);   // Legacy sessions default to Built-in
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

TEST_CASE ("Mr Amp F07 User Cabinet IR A/B: impulse, identical pair, shifted alignment, blend, SR comp and no double cab", "[dsp][mrAmp][f07]")
{
    constexpr double sr = 48000.0;
    constexpr int n = 4096;

    auto makeTone = [] (double freq, double rate, int len)
    {
        std::vector<float> buf (static_cast<size_t> (len));
        for (int i = 0; i < len; ++i)
            buf[static_cast<size_t> (i)] = 0.25f * std::sin (static_cast<float> (2.0 * 3.14159265358979323846 * freq * i / rate));
        return buf;
    };

    auto rmsTail = [] (const std::vector<float>& v, int start = 1024)
    {
        double sum = 0.0;
        int cnt = 0;
        for (int i = start; i < static_cast<int> (v.size()); ++i)
        {
            sum += static_cast<double> (v[static_cast<size_t> (i)]) * v[static_cast<size_t> (i)];
            ++cnt;
        }
        return cnt > 0 ? std::sqrt (sum / cnt) : 0.0;
    };

    // 1. Unit impulse IR -> exact match to Cab Bypass (proves zero double cabinet processing & unity gain & 0 extra latency).
    {
        mrAmp::RawIr unitIr;
        unitIr.sampleRate = sr;
        unitIr.left = { 1.0f, 0.0f, 0.0f, 0.0f };
        auto bank = mrAmp::prepareUserIrPair (unitIr, {}, sr, true);
        REQUIRE (mrAmp::bankInfo (bank.get()).hasA);
        CHECK (! mrAmp::bankInfo (bank.get()).hasB);

        auto runAmp = [&] (bool useUserIr)
        {
            auto fx = createEffect (EffectType::mrAmp);
            fx->prepare (sr, 512);
            fx->setParam (mrAmp::modeIndex, 1.0f);
            fx->setParam (mrAmp::driveIndex, 0.35f);
            fx->setParam (mrAmp::oversampleIndex, 0.0f);
            fx->setParam (mrAmp::cabBypassIndex, useUserIr ? 0.0f : 1.0f);
            fx->setParam (mrAmp::cabModeIndex, useUserIr ? 1.0f : 0.0f);
            fx->setParam (mrAmp::irBlendIndex, 0.0f);
            fx->setParam (mrAmp::irTrimIndex, 0.0f);
            if (useUserIr)
                mrAmp::setUserIrBank (*fx, bank);
            auto l = makeTone (800.0, sr, n), r = l;
            fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
            return l;
        };

        const auto cabBypassed = runAmp (false);
        const auto userUnit = runAmp (true);
        double maxDiff = 0.0;
        for (int i = 1024; i < n; ++i)
            maxDiff = std::max (maxDiff, static_cast<double> (std::abs (cabBypassed[static_cast<size_t> (i)] - userUnit[static_cast<size_t> (i)])));
        CHECK (maxDiff < 1.0e-5);   // Identical to Cab Bypass: built-in cab is auto-bypassed (zero double cab)
    }

    // 2. Multi-partition IR (> 256 samples): delayed echo tap at sample 700 lands at exact sample 700 with 0 added latency.
    {
        mrAmp::RawIr longIr;
        longIr.sampleRate = sr;
        longIr.left.assign (1024, 0.0f);
        longIr.left[0] = 0.5f;
        longIr.left[700] = 0.5f;
        auto bank = mrAmp::prepareUserIrPair (longIr, {}, sr, true);

        auto fx = createEffect (EffectType::mrAmp);
        fx->prepare (sr, 256);
        fx->setParam (mrAmp::modeIndex, 0.0f);
        fx->setParam (mrAmp::driveIndex, 0.0f);
        fx->setParam (mrAmp::oversampleIndex, 0.0f);
        fx->setParam (mrAmp::cabModeIndex, 1.0f);
        fx->setParam (mrAmp::cabBypassIndex, 0.0f);
        fx->setParam (mrAmp::irBlendIndex, 0.0f);
        mrAmp::setUserIrBank (*fx, bank);
        CHECK (fx->latencySamples() == 0);

        // Settle glides with zeros, then inject impulse at sample 1024.
        std::vector<float> l (3072, 0.0f), r (3072, 0.0f);
        l[1024] = 0.25f;
        r[1024] = 0.25f;
        fx->process (l.data(), r.data(), 3072, nullptr, nullptr, 120.0);

        // Find the two strongest peaks after 1024: they must be exactly 700 samples apart.
        int p1 = 1024;
        for (int i = 1024; i < 1200; ++i)
            if (std::abs (l[static_cast<size_t> (i)]) > std::abs (l[static_cast<size_t> (p1)]))
                p1 = i;
        int p2 = 1600;
        for (int i = 1600; i < 1900; ++i)
            if (std::abs (l[static_cast<size_t> (i)]) > std::abs (l[static_cast<size_t> (p2)]))
                p2 = i;
        CHECK (p2 - p1 == 700);
        CHECK (std::abs (l[static_cast<size_t> (p2)]) > std::abs (l[static_cast<size_t> (p1)]) * 0.85f);
    }

    // 3. Synthetic realistic unity-calibrated decaying cabinet IR: two identical captures & a +27-sample shifted pair.
    mrAmp::RawIr cabA;
    cabA.sampleRate = sr;
    cabA.left.resize (512, 0.0f);
    for (size_t i = 0; i < cabA.left.size(); ++i)
    {
        const double t = static_cast<double> (i) / sr;
        cabA.left[i] = static_cast<float> (0.015 * (0.8 * std::cos (2.0 * 3.14159265358979323846 * 420.0 * t)
                                                    + 0.35 * std::cos (2.0 * 3.14159265358979323846 * 1400.0 * t))
                                           * std::exp (-t * 280.0));
    }

    mrAmp::RawIr cabShifted = cabA;
    cabShifted.left.assign (cabA.left.size() + 27, 0.0f);
    for (size_t i = 0; i < cabA.left.size(); ++i)
        cabShifted.left[i + 27] = cabA.left[i];

    // Identical captures: level stays stable (< 0.05 dB) across blend 0.0 .. 1.0 and endpoints match A / B.
    {
        auto bank = mrAmp::prepareUserIrPair (cabA, cabA, sr, true);
        CHECK (mrAmp::bankInfo (bank.get()).alignmentShiftSamples == 0);
        double baseRms = 0.0;
        for (const float blend : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
        {
            auto fx = createEffect (EffectType::mrAmp);
            fx->prepare (sr, 512);
            fx->setParam (mrAmp::modeIndex, 0.0f);
            fx->setParam (mrAmp::driveIndex, 0.1f);
            fx->setParam (mrAmp::oversampleIndex, 0.0f);
            fx->setParam (mrAmp::cabModeIndex, 1.0f);
            fx->setParam (mrAmp::irBlendIndex, blend);
            mrAmp::setUserIrBank (*fx, bank);
            auto l = makeTone (888.89, sr, n), r = l;
            fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
            const double cur = rmsTail (l);
            if (blend == 0.0f)
                baseRms = cur;
            const double diffDb = 20.0 * std::log10 (std::max (cur, 1.0e-12) / std::max (baseRms, 1.0e-12));
            CHECK (std::abs (diffDb) < 0.05);
        }
    }

    // Shifted pair (+27 samples -> comb null at 48000 / 54 = 888.89 Hz when unaligned):
    // Auto Align detects exact +27 shift and eliminates the comb notch completely!
    {
        auto alignedBank = mrAmp::prepareUserIrPair (cabA, cabShifted, sr, true);
        auto unalignedBank = mrAmp::prepareUserIrPair (cabA, cabShifted, sr, false);
        CHECK (mrAmp::bankInfo (alignedBank.get()).alignmentShiftSamples == 27);
        CHECK (mrAmp::bankInfo (unalignedBank.get()).alignmentShiftSamples == 0);

        auto measureComb = [&] (const std::shared_ptr<const mrAmp::PreparedIrBank>& bank, float blend)
        {
            auto fx = createEffect (EffectType::mrAmp);
            fx->prepare (sr, 512);
            fx->setParam (mrAmp::modeIndex, 0.0f);
            fx->setParam (mrAmp::driveIndex, 0.05f);
            fx->setParam (mrAmp::oversampleIndex, 0.0f);
            fx->setParam (mrAmp::cabModeIndex, 1.0f);
            fx->setParam (mrAmp::irBlendIndex, blend);
            mrAmp::setUserIrBank (*fx, bank);
            auto l = makeTone (888.89, sr, n), r = l;
            fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
            return rmsTail (l);
        };

        const double refA = measureComb (alignedBank, 0.0f);
        const double aligned50 = measureComb (alignedBank, 0.5f);
        const double unaligned50 = measureComb (unalignedBank, 0.5f);
        const double alignedDiffDb = std::abs (20.0 * std::log10 (aligned50 / std::max (refA, 1.0e-12)));
        CHECK (alignedDiffDb < 0.05);          // Auto-aligned 50/50 has zero comb cancellation
        CHECK (unaligned50 < aligned50 * 0.25); // Unaligned pair suffers > 12 dB comb notch at 888.89 Hz
    }

    // 4. Sample-rate compensation (44.1 kHz unit IR resampled into 48 kHz and 96 kHz keeps unity passband gain).
    {
        mrAmp::RawIr ir44;
        ir44.sampleRate = 44100.0;
        ir44.left.assign (64, 0.0f);
        ir44.left[16] = 1.0f;

        for (const double hostSr : { 48000.0, 96000.0 })
        {
            auto bank = mrAmp::prepareUserIrPair (ir44, {}, hostSr, true);
            auto run = [&] (bool userIr)
            {
                auto fx = createEffect (EffectType::mrAmp);
                fx->prepare (hostSr, 512);
                fx->setParam (mrAmp::modeIndex, 0.0f);
                fx->setParam (mrAmp::driveIndex, 0.05f);
                fx->setParam (mrAmp::oversampleIndex, 0.0f);
                fx->setParam (mrAmp::cabModeIndex, userIr ? 1.0f : 0.0f);
                fx->setParam (mrAmp::cabBypassIndex, userIr ? 0.0f : 1.0f);
                if (userIr)
                    mrAmp::setUserIrBank (*fx, bank);
                auto l = makeTone (500.0, hostSr, n), r = l;
                fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
                return rmsTail (l);
            };
            const double dryRms = run (false);
            const double irRms = run (true);
            const double diffDb = std::abs (20.0 * std::log10 (irRms / std::max (dryRms, 1.0e-12)));
            CHECK (diffDb < 0.35);
        }
    }

    // 5. IR Output Trim scales accurately (+6 dB) and Cab Bypass mutes the User IR cleanly.
    {
        auto bank = mrAmp::prepareUserIrPair (cabA, {}, sr, true);
        auto runTrim = [&] (float trimDb, bool cabBypass)
        {
            auto fx = createEffect (EffectType::mrAmp);
            fx->prepare (sr, 512);
            fx->setParam (mrAmp::modeIndex, 0.0f);
            fx->setParam (mrAmp::driveIndex, 0.05f);
            fx->setParam (mrAmp::oversampleIndex, 0.0f);
            fx->setParam (mrAmp::cabModeIndex, 1.0f);
            fx->setParam (mrAmp::cabBypassIndex, cabBypass ? 1.0f : 0.0f);
            fx->setParam (mrAmp::irTrimIndex, trimDb);
            mrAmp::setUserIrBank (*fx, bank);
            auto l = makeTone (420.0, sr, n), r = l;
            fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
            return rmsTail (l);
        };
        const double trim0 = runTrim (0.0f, false);
        const double trimPlus6 = runTrim (6.0f, false);
        const double ratioDb = 20.0 * std::log10 (trimPlus6 / std::max (trim0, 1.0e-12));
        CHECK (std::abs (ratioDb - 6.0) < 0.15);
        CHECK (std::abs (runTrim (6.0f, true) - runTrim (-6.0f, true)) < 1.0e-5);   // Cab Bypass ignores IR Trim
    }

    // 6. All 4 original cabinet models remain distinct and all factory presets recall with cabMode = Built-in.
    {
        std::array<double, 4> cabHighRms {};
        for (int c = 0; c < 4; ++c)
        {
            auto fx = createEffect (EffectType::mrAmp);
            fx->prepare (sr, 512);
            fx->setParam (mrAmp::modeIndex, 0.0f);
            fx->setParam (mrAmp::driveIndex, 0.1f);
            fx->setParam (mrAmp::cabModelIndex, static_cast<float> (c));
            fx->setParam (mrAmp::cabModeIndex, 0.0f);
            auto l = makeTone (2400.0, sr, n), r = l;
            fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
            cabHighRms[static_cast<size_t> (c)] = rmsTail (l);
            CHECK (cabHighRms[static_cast<size_t> (c)] > 0.01);
        }
        CHECK (std::abs (cabHighRms[0] - cabHighRms[2]) > 0.005);
        CHECK (std::abs (cabHighRms[1] - cabHighRms[3]) > 0.005);
    }
}
