#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrMachinist.h>
#include <ms/dsp/MrTape.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

// Mr Machinist (ADR-0190) verification: T01 .. T10 plus the hidden performance benchmark.
namespace
{
    constexpr double kTwoPi = 2.0 * std::numbers::pi;
    namespace mm = ms::dsp::mrMachinist;

    using ParamList = std::initializer_list<std::pair<int, float>>;

    std::unique_ptr<Effect> makeFx (double sr = 48000.0, ParamList params = {}, EffectType type = EffectType::mrMachinist)
    {
        auto fx = createEffect (type);
        fx->prepare (sr, 512);
        for (const auto& [idx, v] : params)
            fx->setParam (idx, v);
        fx->reset();   // the first glide value after reset is taken as it is, so controls start settled
        return fx;
    }

    void runBlocks (Effect& fx, std::vector<float>& l, std::vector<float>& r, int block = 256)
    {
        const int n = static_cast<int> (l.size());
        for (int pos = 0; pos < n; pos += block)
        {
            const int chunk = std::min (block, n - pos);
            fx.process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
    }

    std::vector<float> makeSine (double sr, size_t n, double freqHz, float amp, double phase = 0.0)
    {
        std::vector<float> v (n);
        for (size_t i = 0; i < n; ++i)
            v[i] = amp * static_cast<float> (std::sin (kTwoPi * freqHz * static_cast<double> (i) / sr + phase));
        return v;
    }

    float dbToLin (double db) { return static_cast<float> (std::pow (10.0, db / 20.0)); }
    double linToDb (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

    double toneAmp (const std::vector<float>& buf, double sr, double freqHz, size_t start, size_t count)
    {
        const size_t n = std::min (count, buf.size() > start ? buf.size() - start : 0);
        if (n == 0)
            return 0.0;
        double cosSum = 0.0, sinSum = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const double ang = kTwoPi * freqHz * static_cast<double> (i) / sr;
            cosSum += static_cast<double> (buf[start + i]) * std::cos (ang);
            sinSum += static_cast<double> (buf[start + i]) * std::sin (ang);
        }
        return 2.0 * std::hypot (cosSum, sinSum) / static_cast<double> (n);
    }

    double toneDb (const std::vector<float>& buf, double sr, double freqHz, size_t start, size_t count)
    {
        return linToDb (toneAmp (buf, sr, freqHz, start, count));
    }

    double thdRatio (const std::vector<float>& buf, double sr, double f0, size_t start, size_t count)
    {
        const double h1 = toneAmp (buf, sr, f0, start, count);
        double harm = 0.0;
        for (int k = 2; k <= 5; ++k)
        {
            const double a = toneAmp (buf, sr, f0 * k, start, count);
            harm += a * a;
        }
        return std::sqrt (harm) / std::max (h1, 1.0e-12);
    }

    double rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        to = std::min (to, v.size());
        if (to <= from)
            return 0.0;
        double sum = 0.0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return std::sqrt (sum / static_cast<double> (to - from));
    }

    float peakOf (const std::vector<float>& v, size_t from = 0, size_t to = std::numeric_limits<size_t>::max())
    {
        to = std::min (to, v.size());
        float m = 0.0f;
        for (size_t i = from; i < to; ++i)
            m = std::max (m, std::fabs (v[i]));
        return m;
    }

    bool allFinite (const std::vector<float>& v)
    {
        for (const float x : v)
            if (! std::isfinite (x))
                return false;
        return true;
    }

    float maxStep (const std::vector<float>& v, size_t from, size_t to)
    {
        float m = 0.0f;
        for (size_t i = std::max<size_t> (from, 1); i < std::min (to, v.size()); ++i)
            m = std::max (m, std::fabs (v[i] - v[i - 1]));
        return m;
    }

    int findPeakIndex (const std::vector<float>& v)
    {
        int best = -1;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < v.size(); ++i)
            if (std::fabs (v[i]) > bestAbs)
            {
                bestAbs = std::fabs (v[i]);
                best = static_cast<int> (i);
            }
        return best;
    }

    /** Interpolated times (in samples) of positive-going zero crossings from index `from`. */
    std::vector<double> crossings (const std::vector<float>& v, size_t from)
    {
        std::vector<double> t;
        for (size_t i = std::max<size_t> (from, 1); i < v.size(); ++i)
            if (v[i - 1] < 0.0f && v[i] >= 0.0f)
                t.push_back (static_cast<double> (i - 1) + static_cast<double> (-v[i - 1]) / static_cast<double> (v[i] - v[i - 1]));
        return t;
    }

    double spread (const std::vector<double>& x)
    {
        if (x.empty())
            return 0.0;
        const auto [lo, hi] = std::minmax_element (x.begin(), x.end());
        return *hi - *lo;
    }

    std::vector<double> intervals (const std::vector<double>& t)
    {
        std::vector<double> d;
        for (size_t i = 1; i < t.size(); ++i)
            d.push_back (t[i] - t[i - 1]);
        return d;
    }

    /** Steady-state gain in dB of a sine through Mr Machinist relative to its own amplitude. */
    double steadyGainDb (double sr, double freq, float amp, ParamList params, size_t settle = 12000, size_t window = 24000)
    {
        auto fx = makeFx (sr, params);
        const size_t n = settle + window;
        auto l = makeSine (sr, n, freq, amp);
        auto r = l;
        runBlocks (*fx, l, r);
        return toneDb (l, sr, freq, settle, window) - linToDb (amp);
    }

    /** Measured hiss RMS (dBFS) of the left and right channels after `skipSeconds` of silence. */
    std::pair<double, double> hissRmsDb (Effect& fx, double sr, double seconds, double skipSeconds = 1.0)
    {
        const size_t n = static_cast<size_t> (seconds * sr);
        std::vector<float> l (n, 0.0f), r (n, 0.0f);
        runBlocks (fx, l, r, 4800);
        const size_t from = static_cast<size_t> (skipSeconds * sr);
        return { linToDb (rmsOf (l, from, n)), linToDb (rmsOf (r, from, n)) };
    }
}

// =================================================================================================
// T01: registry, parameter contract and Mr Tape preservation
// =================================================================================================
TEST_CASE ("Mr Machinist T01 registry, 7-param contract, aliases and Mr Tape left untouched", "[dsp][mrMachinist][machinist]")
{
    CHECK (allEffectTypes.size() == 49);
    CHECK (std::string (toString (EffectType::mrMachinist)) == "mrMachinist");
    CHECK (std::string (displayName (EffectType::mrMachinist)) == "Mr Machinist");
    CHECK_FALSE (std::string (describe (EffectType::mrMachinist)).empty());
    CHECK (effectTypeFromString ("mrMachinist") == EffectType::mrMachinist);
    CHECK (effectTypeFromString ("mr_machinist") == EffectType::mrMachinist);
    CHECK (effectTypeFromString ("native:mr_machinist") == EffectType::mrMachinist);
    CHECK_FALSE (supportsSidechain (EffectType::mrMachinist));

    bool listed = false;
    for (const auto t : allEffectTypes)
        listed = listed || t == EffectType::mrMachinist;
    CHECK (listed);

    const auto& specs = paramSpecs (EffectType::mrMachinist);
    REQUIRE (specs.size() == 7);
    const std::array<const char*, 7> ids { "inputDb", "drive", "outputDb", "ips", "wowFlutter", "noise", "bias" };
    for (size_t i = 0; i < specs.size(); ++i)
    {
        INFO (ids[i]);
        CHECK (std::string (specs[i].id) == ids[i]);
        CHECK (paramIndex (EffectType::mrMachinist, ids[i]) == static_cast<int> (i));
        CHECK (specs[i].min < specs[i].max);
        CHECK (specs[i].defaultValue >= specs[i].min);
        CHECK (specs[i].defaultValue <= specs[i].max);
    }
    CHECK (mm::inputDbIndex == 0);
    CHECK (mm::driveIndex == 1);
    CHECK (mm::outputDbIndex == 2);
    CHECK (mm::ipsIndex == 3);
    CHECK (mm::wowFlutterIndex == 4);
    CHECK (mm::noiseIndex == 5);
    CHECK (mm::biasIndex == 6);

    CHECK (specs[mm::inputDbIndex].min == -24.0f);
    CHECK (specs[mm::inputDbIndex].max == 24.0f);
    CHECK (specs[mm::driveIndex].min == 0.0f);
    CHECK (specs[mm::driveIndex].max == 10.0f);
    CHECK (specs[mm::outputDbIndex].min == -24.0f);
    CHECK (specs[mm::outputDbIndex].max == 24.0f);
    CHECK (specs[mm::ipsIndex].defaultValue == 1.0f);
    CHECK (choiceCount (specs[mm::ipsIndex]) == 2);
    CHECK (choiceName (specs[mm::ipsIndex], 0.0f) == "7.5 IPS");
    CHECK (choiceName (specs[mm::ipsIndex], 1.0f) == "15 IPS");
    CHECK (specs[mm::wowFlutterIndex].defaultValue == 0.0f);
    CHECK (specs[mm::noiseIndex].defaultValue == 0.0f);
    CHECK (choiceCount (specs[mm::noiseIndex]) == 82);
    CHECK (choiceName (specs[mm::noiseIndex], 0.0f) == "Off");
    CHECK (choiceName (specs[mm::noiseIndex], 1.0f) == "-120 dBFS");
    CHECK (choiceName (specs[mm::noiseIndex], 81.0f) == "-40 dBFS");
    CHECK (specs[mm::biasIndex].min == -1.0f);
    CHECK (specs[mm::biasIndex].max == 1.0f);
    CHECK (specs[mm::biasIndex].defaultValue == 0.0f);

    CHECK (mm::noiseTargetDbfs (1) == Approx (-120.0f));
    CHECK (mm::noiseTargetDbfs (31) == Approx (-90.0f));
    CHECK (mm::noiseTargetDbfs (61) == Approx (-60.0f));
    CHECK (mm::noiseTargetDbfs (81) == Approx (-40.0f));
    CHECK (std::isinf (mm::noiseTargetDbfs (0)));

    // A non-Machinist effect reads back harmless telemetry.
    auto other = createEffect (EffectType::mrTape);
    REQUIRE (other != nullptr);
    const auto otherTel = mm::readTelemetry (*other);
    CHECK_FALSE (otherTel.overload);
    mm::clearOverload (*other);   // must not crash or change anything

    // Mr Tape stays exactly as it was: parameter contract, latency and registration.
    CHECK (std::string (toString (EffectType::mrTape)) == "mrTape");
    CHECK (std::string (displayName (EffectType::mrTape)) == "Mr Tape");
    const auto& tapeSpecs = paramSpecs (EffectType::mrTape);
    REQUIRE (tapeSpecs.size() == 8);
    const std::array<const char*, 8> tapeIds { "speed", "driveDb", "bumpDb", "hfRollHz", "wowFlutter", "noiseOn", "mix", "outputDb" };
    for (size_t i = 0; i < tapeSpecs.size(); ++i)
        CHECK (std::string (tapeSpecs[i].id) == tapeIds[i]);
    CHECK (tapeSpecs[mrTape::noiseOnIndex].defaultValue == 0.0f);
    CHECK (tapeSpecs[mrTape::driveIndex].defaultValue == 4.0f);
    CHECK (builtInPresets (EffectType::mrTape).size() == 11);
    auto tape = makeFx (48000.0, {}, EffectType::mrTape);
    CHECK (tape->latencySamples() == 16);

    auto machinist = makeFx (48000.0);
    CHECK (machinist->latencySamples() == 68);
}

TEST_CASE ("Mr Machinist T01 Mr Tape reference renders stay deterministic, finite and stable", "[dsp][mrMachinist][machinist][mrTape]")
{
    const double sr = 48000.0;
    const size_t n = 24000;
    auto src = makeSine (sr, n, 440.0, 0.3f);
    for (size_t i = 0; i < n; ++i)
        src[i] += 0.1f * static_cast<float> (std::sin (kTwoPi * 3100.0 * static_cast<double> (i) / sr));

    struct Case { const char* label; const char* presetId; double expectedRms; double expectedPeak; };
    // presetId == nullptr renders the plain effect defaults.
    const std::array<Case, 3> cases {
        Case { "defaults", nullptr, 0.25452169227, 0.43041035533 },
        Case { "mix bus", "mrTapeMixBus15", 0.24501829289, 0.40589556098 },
        Case { "warm lo-fi", "mrTapeLoFi75", 0.212692184444, 0.313435614109 },
    };

    for (const auto& c : cases)
    {
        INFO (c.label);
        auto render = [&]
        {
            auto fx = createEffect (EffectType::mrTape);
            fx->prepare (sr, 512);
            if (c.presetId != nullptr)
            {
                const auto* p = findBuiltInPreset (c.presetId);
                REQUIRE (p != nullptr);
                const auto vals = valuesFor (EffectType::mrTape, *p);
                for (size_t i = 0; i < vals.size(); ++i)
                    fx->setParam (static_cast<int> (i), vals[i]);
            }
            fx->reset();
            auto l = src, r = src;
            runBlocks (*fx, l, r);
            return l;
        };
        const auto a = render();
        const auto b = render();
        REQUIRE (allFinite (a));
        CHECK (a == b);   // bit-identical on every run
        const double rms = rmsOf (a, 2000, n);
        CHECK (rms == Approx (c.expectedRms).margin (2.0e-4));      // reference render recorded before Mr Machinist existed
        CHECK (static_cast<double> (peakOf (a)) == Approx (c.expectedPeak).margin (1.0e-3));
    }
}

// =================================================================================================
// T02: INPUT compensation and DRIVE harmonics
// =================================================================================================
TEST_CASE ("Mr Machinist T02 INPUT is compensated and DRIVE adds harmonics at a normalised level", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;

    SECTION ("a -60 dBFS 1 kHz sine keeps its level across INPUT -24 .. +24 dB")
    {
        const float amp = dbToLin (-60.0);
        const double ref = steadyGainDb (sr, 1000.0, amp, { { mm::inputDbIndex, 0.0f } });
        for (const float inputDb : { -24.0f, -12.0f, 0.0f, 12.0f, 24.0f })
        {
            INFO ("inputDb " << inputDb);
            const double g = steadyGainDb (sr, 1000.0, amp, { { mm::inputDbIndex, inputDb } });
            CHECK (std::fabs (g - ref) <= 0.25);
        }
    }

    SECTION ("raising DRIVE raises 2nd and 3rd harmonic energy while small-signal gain stays normalised")
    {
        const size_t settle = 12000, window = 24000;
        std::vector<double> thd, h2, h3;
        for (const float drive : { 0.0f, 5.0f, 10.0f })
        {
            auto fx = makeFx (sr, { { mm::driveIndex, drive } });
            auto l = makeSine (sr, settle + window, 1000.0, dbToLin (-12.0));
            auto r = l;
            runBlocks (*fx, l, r);
            thd.push_back (thdRatio (l, sr, 1000.0, settle, window));
            h2.push_back (toneAmp (l, sr, 2000.0, settle, window));
            h3.push_back (toneAmp (l, sr, 3000.0, settle, window));
        }
        INFO ("thd " << thd[0] << " " << thd[1] << " " << thd[2]);
        CHECK (thd[1] > thd[0] * 1.5);
        CHECK (thd[2] > thd[1] * 1.1);
        CHECK (thd[2] > 0.02);
        CHECK ((h2[2] + h3[2]) > (h2[0] + h3[0]) * 2.0);

        const float quiet = dbToLin (-60.0);
        const double g0 = steadyGainDb (sr, 1000.0, quiet, { { mm::driveIndex, 0.0f } });
        for (const float drive : { 5.0f, 10.0f })
        {
            INFO ("drive " << drive);
            CHECK (std::fabs (steadyGainDb (sr, 1000.0, quiet, { { mm::driveIndex, drive } }) - g0) <= 0.5);
        }
    }
}

// =================================================================================================
// T03: clean OUTPUT trim, overload telemetry
// =================================================================================================
TEST_CASE ("Mr Machinist T03 OUTPUT is a clean linear trim and overload latches until cleared", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    const float amp = dbToLin (-20.0);
    const double ref = steadyGainDb (sr, 1000.0, amp, { { mm::outputDbIndex, 0.0f } });

    for (const float outDb : { -12.0f, -6.0f, 0.0f, 6.0f, 12.0f })
    {
        INFO ("outputDb " << outDb);
        const double g = steadyGainDb (sr, 1000.0, amp, { { mm::outputDbIndex, outDb } });
        CHECK (std::fabs ((g - ref) - static_cast<double> (outDb)) <= 0.05);
    }

    SECTION ("no hidden limiting: +12 dB on a -6 dBFS sine goes well past full scale and trips overload")
    {
        auto fx = makeFx (sr, { { mm::outputDbIndex, 12.0f } });
        CHECK_FALSE (mm::readTelemetry (*fx).overload);
        auto l = makeSine (sr, 24000, 1000.0, dbToLin (-6.0));
        auto r = l;
        runBlocks (*fx, l, r);
        const float pk = peakOf (l, 12000);
        INFO ("peak " << pk);
        CHECK (pk > 1.8f);   // about 2.0 linear (+6 dBFS)
        CHECK (pk < 2.3f);
        CHECK (mm::readTelemetry (*fx).overload);
        CHECK (mm::readTelemetry (*fx).outputPeakDb > 3.0f);

        // Back to a safe level, then clear: the latch stays down.
        fx->setParam (mm::outputDbIndex, 0.0f);
        auto l2 = makeSine (sr, 14400, 1000.0, dbToLin (-6.0));
        auto r2 = l2;
        runBlocks (*fx, l2, r2);
        CHECK (mm::readTelemetry (*fx).overload);   // still latched until cleared
        mm::clearOverload (*fx);
        CHECK_FALSE (mm::readTelemetry (*fx).overload);
        auto l3 = makeSine (sr, 14400, 1000.0, dbToLin (-6.0));
        auto r3 = l3;
        runBlocks (*fx, l3, r3);
        CHECK_FALSE (mm::readTelemetry (*fx).overload);
        CHECK (peakOf (l3, 4000) < 0.6f);
    }

    SECTION ("OUTPUT does not change the harmonic content")
    {
        const size_t settle = 12000, window = 24000;
        std::vector<double> thd;
        for (const float outDb : { -12.0f, 0.0f, 12.0f })
        {
            auto fx = makeFx (sr, { { mm::driveIndex, 6.0f }, { mm::outputDbIndex, outDb } });
            auto l = makeSine (sr, settle + window, 1000.0, dbToLin (-9.0));
            auto r = l;
            runBlocks (*fx, l, r);
            thd.push_back (thdRatio (l, sr, 1000.0, settle, window));
        }
        CHECK (thd[0] == Approx (thd[1]).epsilon (0.02));
        CHECK (thd[2] == Approx (thd[1]).epsilon (0.02));
    }
}

// =================================================================================================
// T04: tape speed and BIAS
// =================================================================================================
TEST_CASE ("Mr Machinist T04 tape speed changes the response, never the pitch or the length", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    const float amp = dbToLin (-30.0);
    auto gain = [&] (double f, float ips) { return steadyGainDb (sr, f, amp, { { mm::ipsIndex, ips } }, 12000, 24000); };

    const double g55_75 = gain (55.0, 0.0f), g55_15 = gain (55.0, 1.0f);
    const double g85_75 = gain (85.0, 0.0f), g85_15 = gain (85.0, 1.0f);
    const double g1k_75 = gain (1000.0, 0.0f), g1k_15 = gain (1000.0, 1.0f);
    const double g12_75 = gain (12000.0, 0.0f), g12_15 = gain (12000.0, 1.0f);
    INFO ("55Hz " << g55_75 << "/" << g55_15 << " 85Hz " << g85_75 << "/" << g85_15 << " 12k " << g12_75 << "/" << g12_15);

    CHECK (g55_75 - g55_15 > 0.8);                       // the slow speed has the deeper bump near 55 Hz
    CHECK ((g55_75 - g85_75) > (g55_15 - g85_15) + 0.5);  // the bump sits lower at 7.5 IPS than at 15 IPS
    CHECK (g12_15 - g12_75 > 1.5);                       // and loses more air
    CHECK (std::fabs (g1k_75 - g1k_15) < 0.6);           // the midrange stays together

    // Same pitch and same length: the interpolated zero-crossing rate is identical.
    std::array<std::vector<double>, 2> cross;
    for (int s = 0; s < 2; ++s)
    {
        auto fx = makeFx (sr, { { mm::ipsIndex, static_cast<float> (s) } });
        auto l = makeSine (sr, 48000, 1000.0, dbToLin (-12.0));
        auto r = l;
        runBlocks (*fx, l, r);
        CHECK (l.size() == 48000);
        cross[static_cast<size_t> (s)] = crossings (l, 12000);
        CHECK (toneAmp (l, sr, 1000.0, 12000, 24000) > toneAmp (l, sr, 1040.0, 12000, 24000) * 20.0);
    }
    REQUIRE (cross[0].size() == cross[1].size());
    CHECK (cross[0].size() >= 740);
    CHECK (cross[0].size() <= 760);
    CHECK ((cross[0].back() - cross[0].front()) / static_cast<double> (cross[0].size() - 1) == Approx (48.0).margin (0.01));
    CHECK ((cross[1].back() - cross[1].front()) / static_cast<double> (cross[1].size() - 1) == Approx (48.0).margin (0.01));

    auto a = makeFx (sr, { { mm::ipsIndex, 0.0f } });
    auto b = makeFx (sr, { { mm::ipsIndex, 1.0f } });
    CHECK (a->latencySamples() == b->latencySamples());
}

TEST_CASE ("Mr Machinist T04 BIAS moves both the tone and the nonlinear response", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    const float quiet = dbToLin (-30.0);
    auto gain = [&] (double f, float bias) { return steadyGainDb (sr, f, quiet, { { mm::biasIndex, bias } }); };

    const double hiNeg = gain (10000.0, -1.0f), hiZero = gain (10000.0, 0.0f), hiPos = gain (10000.0, 1.0f);
    INFO ("10 kHz gain " << hiNeg << " " << hiZero << " " << hiPos);
    CHECK (hiNeg > hiZero + 1.5);   // negative bias: brighter
    CHECK (hiPos < hiZero - 1.5);   // positive bias: softer
    const double loNeg = gain (150.0, -1.0f), loPos = gain (150.0, 1.0f);
    CHECK (loPos > loNeg + 0.5);    // positive bias: denser lower mids

    // The nonlinear response differs at all three settings (hot sine, same drive).
    std::vector<double> thd;
    std::vector<double> evenOdd;
    for (const float bias : { -1.0f, 0.0f, 1.0f })
    {
        auto fx = makeFx (sr, { { mm::driveIndex, 6.0f }, { mm::biasIndex, bias } });
        auto l = makeSine (sr, 36000, 1000.0, dbToLin (-6.0));
        auto r = l;
        runBlocks (*fx, l, r);
        thd.push_back (thdRatio (l, sr, 1000.0, 12000, 24000));
        evenOdd.push_back (toneAmp (l, sr, 2000.0, 12000, 24000) / std::max (toneAmp (l, sr, 3000.0, 12000, 24000), 1.0e-9));
    }
    INFO ("thd " << thd[0] << " " << thd[1] << " " << thd[2] << " even/odd " << evenOdd[0] << " " << evenOdd[1] << " " << evenOdd[2]);
    CHECK (std::fabs (thd[0] - thd[1]) > 0.03 * thd[1]);
    CHECK (std::fabs (thd[2] - thd[1]) > 0.03 * thd[1]);
    CHECK (std::fabs (thd[2] - thd[0]) > 0.03 * thd[1]);
    CHECK (std::fabs (evenOdd[2] - evenOdd[1]) > 0.03 * evenOdd[1]);   // the even / odd balance moves with bias
    CHECK (std::fabs (evenOdd[0] - evenOdd[1]) > 0.03 * evenOdd[1]);
}

TEST_CASE ("Mr Machinist T04 switching tape speed mid-stream is click-free and finite", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    auto fx = makeFx (sr, { { mm::driveIndex, 4.0f } });
    const size_t n = 48000;
    auto l = makeSine (sr, n, 1000.0, dbToLin (-9.0));
    auto r = l;
    const size_t switchAt = 24000;

    std::vector<float> outL (n), outR (n);
    for (size_t pos = 0; pos < n; pos += 128)
    {
        if (pos == switchAt - (switchAt % 128))
            fx->setParam (mm::ipsIndex, 0.0f);
        if (pos == 36000 - (36000 % 128))
            fx->setParam (mm::ipsIndex, 1.0f);
        std::vector<float> bl (l.begin() + static_cast<long> (pos), l.begin() + static_cast<long> (pos + 128));
        std::vector<float> br (bl);
        fx->process (bl.data(), br.data(), 128, nullptr, nullptr, 120.0);
        std::copy (bl.begin(), bl.end(), outL.begin() + static_cast<long> (pos));
        std::copy (br.begin(), br.end(), outR.begin() + static_cast<long> (pos));
    }
    REQUIRE (allFinite (outL));
    REQUIRE (allFinite (outR));
    const float steady = maxStep (outL, 12000, 20000);
    const float across1 = maxStep (outL, 23000, 28000);
    const float across2 = maxStep (outL, 35000, 40000);
    INFO ("steady " << steady << " across " << across1 << " / " << across2);
    CHECK (across1 < steady * 1.6f + 0.01f);
    CHECK (across2 < steady * 1.6f + 0.01f);
    CHECK (peakOf (outL, 12000) < 1.0f);
}

// =================================================================================================
// T05: linked wow / flutter
// =================================================================================================
TEST_CASE ("Mr Machinist T05 wow and flutter is pitch modulation on one shared stereo trajectory", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    const size_t n = 4 * 48000;

    auto renderSine = [&] (float wf, bool offsetRight)
    {
        auto fx = makeFx (sr, { { mm::wowFlutterIndex, wf } });
        auto l = makeSine (sr, n, 1000.0, dbToLin (-12.0));
        auto r = offsetRight ? makeSine (sr, n, 1000.0, dbToLin (-12.0), 1.2) : l;
        runBlocks (*fx, l, r);
        return std::make_pair (l, r);
    };

    const auto [l0, r0] = renderSine (0.0f, false);
    const auto [l5, r5] = renderSine (0.5f, false);
    const auto [l1, r1] = renderSine (1.0f, false);

    const double s0 = spread (intervals (crossings (l0, 8000)));
    const double s5 = spread (intervals (crossings (l5, 8000)));
    const double s1 = spread (intervals (crossings (l1, 8000)));
    INFO ("crossing interval spread " << s0 << " " << s5 << " " << s1);
    CHECK (s0 < 0.005);            // exactly zero movement at zero amount
    CHECK (s5 > 0.03);
    CHECK (s1 > s5 * 1.4);

    // Not a tremolo: the cycle peak level stays flat while the pitch moves.
    auto envelopeSpreadDb = [&] (const std::vector<float>& v)
    {
        double lo = 1.0e9, hi = 0.0;
        for (size_t start = 8000; start + 48 <= v.size(); start += 48)
        {
            const double p = peakOf (v, start, start + 48);
            lo = std::min (lo, p);
            hi = std::max (hi, p);
        }
        return linToDb (hi) - linToDb (lo);
    };
    CHECK (envelopeSpreadDb (l1) < 0.5);

    // Identical L and R stay matched, with hiss Off.
    for (const auto& pair : { std::make_pair (&l5, &r5), std::make_pair (&l1, &r1) })
    {
        float maxDiff = 0.0f;
        for (size_t i = 0; i < n; ++i)
            maxDiff = std::max (maxDiff, std::fabs ((*pair.first)[i] - (*pair.second)[i]));
        CHECK (maxDiff < 1.0e-5f);
    }

    // The trajectory is shared: two channels with different phases move together, so their crossing offset is constant.
    const auto [lp, rp] = renderSine (1.0f, true);
    const auto cl = crossings (lp, 8000);
    const auto cr = crossings (rp, 8000);
    REQUIRE (cl.size() > 500);
    REQUIRE (cr.size() > 500);
    std::vector<double> offsets;
    // The R sine is 1.2 rad ahead of L, so each R crossing precedes its L partner; pair them one to one.
    for (const double tl : cl)
    {
        for (const double tr : cr)
            if (tr > tl - 24.0 && tr <= tl + 24.0)
            {
                offsets.push_back (tr - tl);
                break;
            }
    }
    REQUIRE (offsets.size() > 400);
    INFO ("L/R crossing offset spread " << spread (offsets) << ", L interval spread " << spread (intervals (cl)));
    CHECK (spread (offsets) < 0.12);   // only the tiny trajectory slope across the fixed 9-sample offset remains
    CHECK (spread (offsets) < 0.3 * spread (intervals (cl)));   // independent trajectories would match the interval spread
    CHECK (spread (intervals (cl)) > 0.1);
}

TEST_CASE ("Mr Machinist T05 wow and flutter is deterministic after reset, with and without hiss", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    for (const float noise : { 0.0f, 61.0f })
    {
        auto fx = makeFx (sr, { { mm::wowFlutterIndex, 0.7f }, { mm::driveIndex, 3.0f }, { mm::noiseIndex, noise } });
        const auto src = makeSine (sr, 48000, 440.0, 0.25f);
        auto a = src, ar = src;
        runBlocks (*fx, a, ar, 100);
        fx->reset();
        auto b = src, br = src;
        runBlocks (*fx, b, br, 777);
        CHECK (a == b);
        CHECK (ar == br);
    }
}

// =================================================================================================
// T06: calibrated, repeatable hiss and silence
// =================================================================================================
TEST_CASE ("Mr Machinist T06 NOISE Off is exact silence and switching it off ramps without a burst", "[dsp][mrMachinist][machinist][noise]")
{
    const double sr = 48000.0;
    {
        auto fx = makeFx (sr, { { mm::driveIndex, 10.0f }, { mm::inputDbIndex, 24.0f }, { mm::outputDbIndex, 24.0f } });
        std::vector<float> l (static_cast<size_t> (5 * sr), 0.0f), r (l.size(), 0.0f);
        runBlocks (*fx, l, r, 4800);
        CHECK (peakOf (l) == 0.0f);
        CHECK (peakOf (r) == 0.0f);
    }
    {
        auto fx = makeFx (sr, { { mm::noiseIndex, 81.0f } });
        std::vector<float> l (static_cast<size_t> (sr), 0.0f), r (l.size(), 0.0f);
        runBlocks (*fx, l, r, 256);
        const float hissPeak = peakOf (l, 4800);
        CHECK (hissPeak > 0.01f);

        fx->setParam (mm::noiseIndex, 0.0f);
        std::vector<float> l2 (static_cast<size_t> (sr), 0.0f), r2 (l2.size(), 0.0f);
        runBlocks (*fx, l2, r2, 256);
        CHECK (peakOf (l2, 0, 4800) <= hissPeak * 1.05f);   // never a burst louder than the hiss itself
        CHECK (maxStep (l2, 0, 4800) <= 2.2f * hissPeak);
        // Smooth: the level only falls.
        CHECK (rmsOf (l2, 0, 48) > rmsOf (l2, 480, 528));
        CHECK (peakOf (l2, 4800) == 0.0f);   // exact silence after the ramp
        CHECK (peakOf (r2, 4800) == 0.0f);
        for (size_t i = 4800; i < l2.size(); ++i)
            REQUIRE (l2[i] == 0.0f);
    }
}

TEST_CASE ("Mr Machinist T06 hiss RMS hits its calibrated target over 30 s at 48 kHz", "[dsp][mrMachinist][machinist][noise]")
{
    const double sr = 48000.0;
    for (const int idx : { 1, 31, 61, 81 })
    {
        const double target = mm::noiseTargetDbfs (idx);
        auto fx = makeFx (sr, { { mm::noiseIndex, static_cast<float> (idx) } });
        const auto [lDb, rDb] = hissRmsDb (*fx, sr, 30.0, 1.0);
        INFO ("noise index " << idx << " target " << target << " measured " << lDb << " / " << rDb);
        CHECK (std::fabs (lDb - target) <= 1.0);
        CHECK (std::fabs (rDb - target) <= 1.0);
    }
}

TEST_CASE ("Mr Machinist T06 hiss RMS is calibrated at 44.1, 88.2 and 96 kHz", "[dsp][mrMachinist][machinist][noise]")
{
    for (const double sr : { 44100.0, 88200.0, 96000.0 })
        for (const int idx : { 31, 81 })
        {
            const double target = mm::noiseTargetDbfs (idx);
            auto fx = makeFx (sr, { { mm::noiseIndex, static_cast<float> (idx) } });
            const auto [lDb, rDb] = hissRmsDb (*fx, sr, 6.0, 1.0);
            INFO ("sr " << sr << " index " << idx << " measured " << lDb << " / " << rDb);
            CHECK (std::fabs (lDb - target) <= 1.0);
            CHECK (std::fabs (rDb - target) <= 1.0);
        }
}

TEST_CASE ("Mr Machinist T06 hiss ignores INPUT and DRIVE, follows OUTPUT, and instances are decorrelated", "[dsp][mrMachinist][machinist][noise]")
{
    const double sr = 48000.0;
    auto measure = [&] (ParamList params)
    {
        auto fx = makeFx (sr, params);
        return hissRmsDb (*fx, sr, 6.0, 0.5).first;
    };
    const double base = measure ({ { mm::noiseIndex, 61.0f } });

    for (const float inputDb : { -24.0f, 0.0f, 24.0f })
        for (const float drive : { 0.0f, 10.0f })
        {
            INFO ("inputDb " << inputDb << " drive " << drive);
            CHECK (std::fabs (measure ({ { mm::noiseIndex, 61.0f }, { mm::inputDbIndex, inputDb }, { mm::driveIndex, drive } }) - base) <= 0.1);
        }

    CHECK (measure ({ { mm::noiseIndex, 61.0f }, { mm::outputDbIndex, 6.0f } }) - base == Approx (6.0).margin (0.1));
    CHECK (measure ({ { mm::noiseIndex, 61.0f }, { mm::outputDbIndex, -12.0f } }) - base == Approx (-12.0).margin (0.1));

    // Two instances use different seeds: summing them gains about 3 dB, not 6 dB.
    const size_t n = static_cast<size_t> (8 * sr);
    auto a = makeFx (sr, { { mm::noiseIndex, 61.0f } });
    auto b = makeFx (sr, { { mm::noiseIndex, 61.0f } });
    std::vector<float> al (n, 0.0f), ar (n, 0.0f), bl (n, 0.0f), br (n, 0.0f);
    runBlocks (*a, al, ar, 4800);
    runBlocks (*b, bl, br, 4800);
    const size_t from = 24000;
    std::vector<float> sum (n);
    double cross = 0.0, aa = 0.0, bb = 0.0, lr = 0.0, llr = 0.0, rrr = 0.0;
    for (size_t i = 0; i < n; ++i)
        sum[i] = al[i] + bl[i];
    for (size_t i = from; i < n; ++i)
    {
        cross += static_cast<double> (al[i]) * static_cast<double> (bl[i]);
        aa += static_cast<double> (al[i]) * static_cast<double> (al[i]);
        bb += static_cast<double> (bl[i]) * static_cast<double> (bl[i]);
        lr += static_cast<double> (al[i]) * static_cast<double> (ar[i]);
        llr += static_cast<double> (ar[i]) * static_cast<double> (ar[i]);
        rrr += static_cast<double> (bl[i]) * static_cast<double> (br[i]);
    }
    const double rise = linToDb (rmsOf (sum, from, n)) - linToDb (rmsOf (al, from, n));
    INFO ("sum rise " << rise << " dB, correlation " << cross / std::sqrt (aa * bb));
    CHECK (rise == Approx (3.0).margin (0.5));
    CHECK (std::fabs (cross / std::sqrt (aa * bb)) < 0.02);
    CHECK (std::fabs (lr / std::sqrt (aa * llr)) < 0.02);   // left and right hiss differ inside one instance
    CHECK (std::isfinite (rrr));

    // Each instance repeats exactly after reset.
    auto one = [&] (Effect& fx)
    {
        fx.reset();
        std::vector<float> l (48000, 0.0f), r (48000, 0.0f);
        runBlocks (fx, l, r, 1000);
        return std::make_pair (l, r);
    };
    const auto a1 = one (*a);
    const auto a2 = one (*a);
    const auto b1 = one (*b);
    const auto b2 = one (*b);
    CHECK (a1 == a2);
    CHECK (b1 == b2);
    CHECK (a1.first != b1.first);
    CHECK (a1.first != a1.second);
}

// =================================================================================================
// T07: exact latency and 4x oversampling
// =================================================================================================
TEST_CASE ("Mr Machinist T07 impulse lands exactly on the reported latency at every sample rate", "[dsp][mrMachinist][machinist]")
{
    const std::array<std::pair<double, int>, 4> rates { { { 44100.0, 64 }, { 48000.0, 68 }, { 88200.0, 108 }, { 96000.0, 116 } } };
    for (const auto& [sr, expected] : rates)
        for (const float ips : { 0.0f, 1.0f })
        {
            INFO ("sr " << sr << " ips " << ips);
            auto fx = makeFx (sr, { { mm::ipsIndex, ips } });
            CHECK (fx->latencySamples() == expected);
            std::vector<float> l (2048, 0.0f), r (2048, 0.0f);
            l[0] = r[0] = 0.1f;
            runBlocks (*fx, l, r, 333);
            CHECK (findPeakIndex (l) == fx->latencySamples());
            CHECK (findPeakIndex (r) == fx->latencySamples());
            // Stays put when the block size changes and after a reset.
            fx->reset();
            std::vector<float> l2 (2048, 0.0f), r2 (2048, 0.0f);
            l2[0] = r2[0] = 0.1f;
            runBlocks (*fx, l2, r2, 64);
            CHECK (l2 == l);
        }
}

TEST_CASE ("Mr Machinist T07 4x oversampling suppresses foldback aliasing of a driven 11.5 kHz sine", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    const size_t settle = 12000, window = 48000, n = settle + window;
    auto fx = makeFx (sr, { { mm::driveIndex, 8.0f }, { mm::inputDbIndex, 12.0f } });
    auto l = makeSine (sr, n, 11500.0, 0.25f);
    auto r = l;
    runBlocks (*fx, l, r);
    REQUIRE (allFinite (l));

    // Base-rate reference: the same kind of saturating waveshaper with no oversampling.
    const float gain = dbToLin (12.0) * 0.25f;
    std::vector<float> ref (n);
    for (size_t i = 0; i < n; ++i)
    {
        const float u = gain * static_cast<float> (std::sin (kTwoPi * 11500.0 * static_cast<double> (i) / sr));
        ref[i] = std::tanh (3.8f * u) / 3.8f;
    }

    // Third, fourth and fifth harmonics (34.5, 46 and 57.5 kHz) fold back onto these in-band frequencies.
    auto aliasEnergy = [&] (const std::vector<float>& v)
    {
        double e = 0.0;
        for (const double f : { 13500.0, 2000.0, 9500.0 })
        {
            const double a = toneAmp (v, sr, f, settle, window);
            e += a * a;
        }
        return std::sqrt (e) / std::max (toneAmp (v, sr, 11500.0, settle, window), 1.0e-9);
    };
    const double aliasMachinist = aliasEnergy (l);
    const double aliasRef = aliasEnergy (ref);
    INFO ("alias/fundamental: machinist " << aliasMachinist << " reference " << aliasRef);
    CHECK (aliasRef > 0.02);                       // the reference really aliases
    CHECK (aliasMachinist < aliasRef * 0.1);       // at least 20 dB cleaner
    CHECK (toneAmp (l, sr, 11500.0, settle, window) > 0.05);   // and the tone is still there
}

// =================================================================================================
// T08: presets and invalid input
// =================================================================================================
TEST_CASE ("Mr Machinist T08 factory presets are 45 valid rows and Init / Clean is the neutral default", "[dsp][mrMachinist][machinist][presets]")
{
    const auto& bank = builtInPresets (EffectType::mrMachinist);
    REQUIRE (bank.size() == 45);
    const auto& specs = paramSpecs (EffectType::mrMachinist);

    const std::vector<std::pair<std::string, size_t>> expectedOrder {
        { "Default", 1 }, { "Vocals", 12 }, { "Drums", 8 }, { "Guitars", 6 },
        { "Bass", 4 }, { "Keys", 6 }, { "Bus", 4 }, { "Texture", 4 } };
    std::vector<std::pair<std::string, size_t>> seen;
    for (const auto& p : bank)
    {
        if (seen.empty() || seen.back().first != p.group)
            seen.emplace_back (p.group, 0);
        ++seen.back().second;
    }
    CHECK (seen == expectedOrder);

    auto ascii = [] (const std::string& s)
    {
        for (const unsigned char c : s)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    };
    auto lower = [] (std::string s)
    {
        std::transform (s.begin(), s.end(), s.begin(), [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
        return s;
    };

    std::set<std::string> ids, names;
    std::set<std::vector<float>> vectors;
    int texture = 0, musical = 0;
    const double sr = 48000.0;
    for (const auto& p : bank)
    {
        INFO (p.id << " (" << p.name << ")");
        CHECK (ids.insert (p.id).second);
        CHECK (names.insert (p.name).second);
        CHECK (p.id.rfind ("mrMachinist", 0) == 0);
        CHECK (ascii (p.name));
        CHECK (ascii (p.description));
        CHECK (ascii (p.group));
        CHECK_FALSE (p.description.empty());
        REQUIRE (p.params.size() == 7);   // every row states every parameter
        for (const auto& [pid, value] : p.params)
        {
            const int idx = paramIndex (EffectType::mrMachinist, pid);
            REQUIRE (idx >= 0);
            CHECK (std::isfinite (value));
            CHECK (value >= specs[static_cast<size_t> (idx)].min);
            CHECK (value <= specs[static_cast<size_t> (idx)].max);
        }
        const auto vals = valuesFor (EffectType::mrMachinist, p);
        REQUIRE (vals.size() == 7);
        CHECK (vectors.insert (vals).second);

        const float noise = vals[mm::noiseIndex];
        if (p.group == "Texture")
        {
            ++texture;
            CHECK (noise > 0.0f);
            CHECK ((lower (p.name).find ("hiss") != std::string::npos || lower (p.description).find ("hiss") != std::string::npos));
        }
        else
        {
            ++musical;
            CHECK (noise == 0.0f);   // musical presets never add hiss
        }

        // Every preset renders finite audio at a sane level.
        auto fx = makeFx (sr);
        for (size_t i = 0; i < vals.size(); ++i)
            fx->setParam (static_cast<int> (i), vals[i]);
        fx->reset();
        auto l = makeSine (sr, 9600, 1000.0, dbToLin (-12.0));
        auto r = l;
        runBlocks (*fx, l, r);
        CHECK (allFinite (l));
        CHECK (peakOf (l, 4800) < 1.5f);
        CHECK (peakOf (l, 4800) > 0.05f);
    }
    CHECK (texture == 4);
    CHECK (musical == 41);   // Init / Clean plus 40 musical presets

    EffectType foundType = EffectType::eq;
    const auto* init = findBuiltInPreset ("mrMachinistInitClean", &foundType);
    REQUIRE (init != nullptr);
    CHECK (foundType == EffectType::mrMachinist);
    CHECK (bank.front().id == "mrMachinistInitClean");
    CHECK (bank.front().name == "Init / Clean");
    const auto iv = valuesFor (EffectType::mrMachinist, *init);
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (iv[i] == Approx (specs[i].defaultValue));
    CHECK (iv[mm::noiseIndex] == 0.0f);
}

TEST_CASE ("Mr Machinist T08 invalid, NaN and out-of-range parameter values are clamped safely", "[dsp][mrMachinist][machinist]")
{
    const double sr = 48000.0;
    auto fx = makeFx (sr);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Non-finite values are ignored: the previous value survives.
    fx->setParam (mm::inputDbIndex, 6.0f);
    fx->setParam (mm::inputDbIndex, nan);
    CHECK (fx->param (mm::inputDbIndex) == 6.0f);
    fx->setParam (mm::inputDbIndex, inf);
    CHECK (fx->param (mm::inputDbIndex) == 6.0f);
    fx->setParam (mm::inputDbIndex, -inf);
    CHECK (fx->param (mm::inputDbIndex) == 6.0f);

    // Out-of-range values clamp to the spec limits.
    fx->setParam (mm::inputDbIndex, 1.0e9f);   CHECK (fx->param (mm::inputDbIndex) == 24.0f);
    fx->setParam (mm::inputDbIndex, -1.0e9f);  CHECK (fx->param (mm::inputDbIndex) == -24.0f);
    fx->setParam (mm::driveIndex, 99.0f);      CHECK (fx->param (mm::driveIndex) == 10.0f);
    fx->setParam (mm::driveIndex, -5.0f);      CHECK (fx->param (mm::driveIndex) == 0.0f);
    fx->setParam (mm::outputDbIndex, 500.0f);  CHECK (fx->param (mm::outputDbIndex) == 24.0f);
    fx->setParam (mm::outputDbIndex, -500.0f); CHECK (fx->param (mm::outputDbIndex) == -24.0f);
    fx->setParam (mm::ipsIndex, 7.0f);         CHECK (fx->param (mm::ipsIndex) == 1.0f);
    fx->setParam (mm::ipsIndex, -7.0f);        CHECK (fx->param (mm::ipsIndex) == 0.0f);
    fx->setParam (mm::wowFlutterIndex, 3.0f);  CHECK (fx->param (mm::wowFlutterIndex) == 1.0f);
    fx->setParam (mm::wowFlutterIndex, -3.0f); CHECK (fx->param (mm::wowFlutterIndex) == 0.0f);
    fx->setParam (mm::noiseIndex, 500.0f);     CHECK (fx->param (mm::noiseIndex) == 81.0f);
    fx->setParam (mm::noiseIndex, -500.0f);    CHECK (fx->param (mm::noiseIndex) == 0.0f);
    fx->setParam (mm::biasIndex, 9.0f);        CHECK (fx->param (mm::biasIndex) == 1.0f);
    fx->setParam (mm::biasIndex, -9.0f);       CHECK (fx->param (mm::biasIndex) == -1.0f);

    // Bad indices do nothing.
    fx->setParam (-1, 1.0f);
    fx->setParam (7, 1.0f);
    fx->setParam (1000, 1.0f);

    // And the worst corner still renders finite audio.
    fx->setParam (mm::inputDbIndex, 1.0e9f);
    fx->setParam (mm::driveIndex, 99.0f);
    fx->setParam (mm::outputDbIndex, 500.0f);
    fx->setParam (mm::wowFlutterIndex, 3.0f);
    fx->setParam (mm::noiseIndex, 500.0f);
    fx->reset();
    auto l = makeSine (sr, 9600, 440.0, 0.9f);
    auto r = l;
    runBlocks (*fx, l, r);
    CHECK (allFinite (l));
    CHECK (allFinite (r));
}

// =================================================================================================
// T09: VU calibration
// =================================================================================================
TEST_CASE ("Mr Machinist T09 VU reads 0 for a -18 dBFS 1 kHz sine, survives opposite polarity and ignores OUTPUT and NOISE", "[dsp][mrMachinist][machinist][vu]")
{
    const double sr = 48000.0;
    const size_t n = static_cast<size_t> (2.0 * sr);
    constexpr float refPeak = 0.12589254f;

    auto vuFor = [&] (ParamList params, bool opposite = false)
    {
        auto fx = makeFx (sr, params);
        auto l = makeSine (sr, n, 1000.0, refPeak);
        auto r = l;
        if (opposite)
            for (auto& x : r)
                x = -x;
        runBlocks (*fx, l, r);
        return static_cast<double> (mm::readTelemetry (*fx).vuDb);
    };

    const double vu = vuFor ({});
    INFO ("vu " << vu);
    CHECK (std::fabs (vu) <= 0.5);

    const double vuOpposite = vuFor ({}, true);
    INFO ("opposite polarity vu " << vuOpposite);
    CHECK (std::fabs (vuOpposite) <= 0.5);
    CHECK (vuOpposite == Approx (vu).margin (0.05));

    for (const float outDb : { -12.0f, 12.0f })
    {
        INFO ("outputDb " << outDb);
        CHECK (vuFor ({ { mm::outputDbIndex, outDb } }) == Approx (vu).margin (0.05));
    }
    for (const float noise : { 1.0f, 61.0f, 81.0f })
    {
        INFO ("noise " << noise);
        CHECK (vuFor ({ { mm::noiseIndex, noise } }) == Approx (vu).margin (0.05));
    }

    // INPUT is ahead of the tap, so it does move the meter.
    const double vu6 = vuFor ({ { mm::inputDbIndex, 6.0f } });
    const double vu12 = vuFor ({ { mm::inputDbIndex, 12.0f } });
    const double vuM6 = vuFor ({ { mm::inputDbIndex, -6.0f } });
    INFO ("vu at input -6/+6/+12: " << vuM6 << " " << vu6 << " " << vu12);
    CHECK (vu6 > vu + 4.0);
    CHECK (vu12 > vu6 + 3.0);
    CHECK (vuM6 < vu - 4.0);

    // The meter is readable at the start and cleared by reset.
    auto fx = makeFx (sr);
    CHECK (mm::readTelemetry (*fx).vuDb < -10.0f);
    const auto tel = mm::readTelemetry (*fx);
    CHECK_FALSE (tel.overload);
}

// =================================================================================================
// T10: stress and performance
// =================================================================================================
TEST_CASE ("Mr Machinist T10 block size never changes the audio and every output stays finite", "[dsp][mrMachinist][machinist][stress]")
{
    const double sr = 48000.0;
    const size_t n = 24000;
    auto src = makeSine (sr, n, 523.0, 0.4f);
    for (size_t i = 0; i < n; ++i)
        src[i] += 0.15f * static_cast<float> (std::sin (kTwoPi * 4100.0 * static_cast<double> (i) / sr));

    std::vector<float> reference;
    // One instance: reset() restores its own hiss seed, so every block size must give the same audio.
    auto fx = makeFx (sr, { { mm::driveIndex, 5.0f }, { mm::wowFlutterIndex, 0.4f }, { mm::noiseIndex, 41.0f }, { mm::biasIndex, 0.3f } });
    for (const int block : { 256, 1, 13, 64, 1024, 4096 })
    {
        INFO ("block " << block);
        fx->reset();
        auto l = src, r = src;
        runBlocks (*fx, l, r, block);
        REQUIRE (allFinite (l));
        REQUIRE (allFinite (r));
        if (reference.empty())
            reference = l;
        else
        {
            float maxDiff = 0.0f;
            for (size_t i = 0; i < n; ++i)
                maxDiff = std::max (maxDiff, std::fabs (l[i] - reference[i]));
            CHECK (maxDiff < 1.0e-6f);
        }
    }
}

TEST_CASE ("Mr Machinist T10 sample rate changes, reset and hostile input are sanitised", "[dsp][mrMachinist][machinist][stress]")
{
    for (const double sr : { 8000.0, 22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        INFO ("sr " << sr);
        auto fx = createEffect (EffectType::mrMachinist);
        fx->prepare (48000.0, 256);
        fx->prepare (sr, 256);   // re-preparing at a new rate
        fx->setParam (mm::driveIndex, 7.0f);
        fx->setParam (mm::wowFlutterIndex, 1.0f);
        fx->setParam (mm::noiseIndex, 70.0f);
        fx->reset();
        CHECK (fx->latencySamples() >= 16 + 4 + 4);
        const size_t n = 8192;
        auto l = makeSine (sr, n, 997.0, 0.5f);
        auto r = l;
        runBlocks (*fx, l, r, 500);
        CHECK (allFinite (l));
        CHECK (allFinite (r));

        // reset() returns to a state that renders the same as a new instance with the same seed state.
        fx->reset();
        auto l2 = makeSine (sr, n, 997.0, 0.5f);
        auto r2 = l2;
        runBlocks (*fx, l2, r2, 500);
        CHECK (l == l2);
    }

    // NaN, infinities, denormals and enormous values never escape.
    auto fx = makeFx (48000.0, { { mm::driveIndex, 9.0f }, { mm::inputDbIndex, 24.0f }, { mm::wowFlutterIndex, 0.8f } });
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float denorm = std::numeric_limits<float>::denorm_min();
    std::vector<float> l (16384, 0.0f), r (16384, 0.0f);
    for (size_t i = 0; i < l.size(); ++i)
    {
        switch (i % 8)
        {
            case 0: l[i] = nan;  r[i] = inf;   break;
            case 1: l[i] = -inf; r[i] = nan;   break;
            case 2: l[i] = 1.0e30f; r[i] = -1.0e30f; break;
            case 3: l[i] = denorm; r[i] = -denorm; break;
            case 4: l[i] = 0.3f; r[i] = -0.3f; break;
            default: l[i] = 0.0f; r[i] = 1.0e-40f; break;
        }
    }
    runBlocks (*fx, l, r, 333);
    CHECK (allFinite (l));
    CHECK (allFinite (r));
    CHECK (peakOf (l) < 100.0f);
    CHECK (peakOf (r) < 100.0f);
    for (size_t i = 0; i < l.size(); ++i)
    {
        CHECK (std::fpclassify (l[i]) != FP_SUBNORMAL);
        CHECK (std::fpclassify (r[i]) != FP_SUBNORMAL);
    }

    // A silent tail after a loud burst decays to exact zero with no denormal residue.
    auto tail = makeFx (48000.0, { { mm::driveIndex, 6.0f }, { mm::biasIndex, 0.5f }, { mm::wowFlutterIndex, 0.3f } });
    const size_t total = 6 * 48000;
    auto tl = makeSine (48000.0, total, 220.0, 0.5f);
    for (size_t i = 24000; i < total; ++i)
        tl[i] = 0.0f;
    auto tr = tl;
    runBlocks (*tail, tl, tr, 480);
    bool subnormal = false;
    for (const float x : tl)
        subnormal = subnormal || std::fpclassify (x) == FP_SUBNORMAL;
    CHECK_FALSE (subnormal);
    INFO ("tail peak in the last second " << peakOf (tl, total - 48000));
    CHECK (peakOf (tl, total - 48000) == 0.0f);
}

TEST_CASE ("Mr Machinist T10 performance benchmark", "[.perf][machinist-perf]")
{
    const double sr = 48000.0;
    const double seconds = 4.0;
    const size_t total = static_cast<size_t> (seconds * sr);
    auto src = makeSine (sr, total, 330.0, 0.3f);
    for (size_t i = 0; i < total; ++i)
        src[i] += 0.1f * static_cast<float> (std::sin (kTwoPi * 3700.0 * static_cast<double> (i) / sr));

    for (const int block : { 64, 256 })
        for (const int instances : { 1, 8, 16 })
        {
            std::vector<std::unique_ptr<Effect>> fxs;
            for (int k = 0; k < instances; ++k)
            {
                fxs.push_back (makeFx (sr, { { mm::driveIndex, 5.0f }, { mm::wowFlutterIndex, 0.5f }, { mm::noiseIndex, 61.0f }, { mm::biasIndex, 0.2f } }));
                fxs.back()->prepare (sr, block);
                for (const auto& [idx, v] : ParamList { { mm::driveIndex, 5.0f }, { mm::wowFlutterIndex, 0.5f }, { mm::noiseIndex, 61.0f }, { mm::biasIndex, 0.2f } })
                    fxs.back()->setParam (idx, v);
                fxs.back()->reset();
            }
            std::vector<float> l (static_cast<size_t> (block)), r (static_cast<size_t> (block));
            const auto start = std::chrono::steady_clock::now();
            double sink = 0.0;
            for (size_t pos = 0; pos + static_cast<size_t> (block) <= total; pos += static_cast<size_t> (block))
                for (auto& fx : fxs)
                {
                    std::copy (src.begin() + static_cast<long> (pos), src.begin() + static_cast<long> (pos) + block, l.begin());
                    r = l;
                    fx->process (l.data(), r.data(), block, nullptr, nullptr, 120.0);
                    sink += static_cast<double> (l[0]);
                }
            const double elapsed = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
            const double cpuPercent = 100.0 * elapsed / seconds;
            std::cout << "[machinist-perf] instances=" << instances << " block=" << block << " 48kHz  cpu="
                      << std::fixed << std::setprecision(2) << cpuPercent << "% of real time ("
                      << std::setprecision(3) << cpuPercent / instances << "% per instance)" << " sink=" << sink << std::endl;
            CHECK (std::isfinite (sink));
            if (instances == 16)
                CHECK (cpuPercent < 100.0);
        }
}
