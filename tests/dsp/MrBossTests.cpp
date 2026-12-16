#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrBoss.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

// Mr Boss (ADR-0191) verification: registry, unity at DRIVE 0, clean OUT trim, six voicings, 4x oversampling and
// PDC, phase-locked MIX, click-free bypass, 18 factory presets, telemetry and stress, plus a hidden benchmark.
namespace
{
    constexpr double kTwoPi = 2.0 * std::numbers::pi;
    namespace mb = ms::dsp::mrBoss;

    using ParamList = std::initializer_list<std::pair<int, float>>;

    constexpr std::array<const char*, 6> kTypeNames { "EDGY", "CRUNCHY", "BREAKY", "SILKY", "BASSY", "DUSTY" };

    std::unique_ptr<Effect> makeFx (double sr = 48000.0, ParamList params = {})
    {
        auto fx = createEffect (EffectType::mrBoss);
        fx->prepare (sr, 512);
        for (const auto& [idx, v] : params)
            fx->setParam (idx, v);
        fx->reset();   // the first glide value after reset is taken as it is, so controls start settled
        return fx;
    }

    std::unique_ptr<Effect> makeFxFrom (double sr, const std::vector<std::pair<int, float>>& params)
    {
        auto fx = createEffect (EffectType::mrBoss);
        fx->prepare (sr, 512);
        for (const auto& [idx, v] : params)
            fx->setParam (idx, v);
        fx->reset();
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

    /** Level of harmonic k*f0 relative to the fundamental (dB), floored at -120 dB. */
    double harmonicDbc (const std::vector<float>& buf, double sr, double f0, int k, size_t start, size_t count)
    {
        const double h1 = toneAmp (buf, sr, f0, start, count);
        const double hk = toneAmp (buf, sr, f0 * k, start, count);
        return std::max (-120.0, linToDb (hk / std::max (h1, 1.0e-12)));
    }

    double thdDb (const std::vector<float>& buf, double sr, double f0, size_t start, size_t count)
    {
        const double h1 = toneAmp (buf, sr, f0, start, count);
        double harm = 0.0;
        for (int k = 2; k <= 6; ++k)
        {
            const double a = toneAmp (buf, sr, f0 * k, start, count);
            harm += a * a;
        }
        return std::max (-120.0, linToDb (std::sqrt (harm) / std::max (h1, 1.0e-12)));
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

    double meanOf (const std::vector<float>& v, size_t from, size_t to)
    {
        to = std::min (to, v.size());
        if (to <= from)
            return 0.0;
        double sum = 0.0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]);
        return sum / static_cast<double> (to - from);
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

    /** Largest |out[i] - in[i - delay]| over i >= from (the PDC-aligned dry comparison). */
    float maxDiffAgainstDelayed (const std::vector<float>& out, const std::vector<float>& in, int delay, size_t from = 0)
    {
        float m = 0.0f;
        for (size_t i = std::max<size_t> (from, static_cast<size_t> (delay)); i < out.size(); ++i)
            m = std::max (m, std::fabs (out[i] - in[i - static_cast<size_t> (delay)]));
        return m;
    }

    /** Deterministic three-tone program used by the product's own level calibration: -12 dBFS peak. */
    std::vector<float> makeProgram (double sr, size_t n)
    {
        std::vector<float> v (n);
        double peak = 0.0;
        std::vector<double> d (n);
        for (size_t i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            d[i] = std::sin (kTwoPi * 220.0 * t) + 0.8 * std::sin (kTwoPi * 1100.0 * t + 0.7) + 0.6 * std::sin (kTwoPi * 3300.0 * t + 1.9);
            peak = std::max (peak, std::fabs (d[i]));
        }
        for (size_t i = 0; i < n; ++i)
            v[i] = static_cast<float> (d[i] * 0.2512 / peak);
        return v;
    }

    /** Steady-state gain in dB of a sine through Mr Boss relative to its own amplitude. */
    double steadyGainDb (double sr, double freq, float amp, ParamList params, size_t settle = 12000)
    {
        auto fx = makeFx (sr, params);
        const size_t window = static_cast<size_t> (sr);
        auto l = makeSine (sr, settle + window, freq, amp);
        auto r = l;
        runBlocks (*fx, l, r);
        return toneDb (l, sr, freq, settle, window) - linToDb (amp);
    }

    /** A processed copy of `in` (both channels the same). */
    std::vector<float> process (double sr, ParamList params, const std::vector<float>& in, int block = 256)
    {
        auto fx = makeFx (sr, params);
        auto l = in;
        auto r = in;
        runBlocks (*fx, l, r, block);
        return l;
    }

    // Nine non-harmonic tones (integer Hz, coherent over a 1 s window) and the intermodulation lines they create.
    constexpr std::array<double, 9> kMultiTones { 150.0, 330.0, 700.0, 1250.0, 2100.0, 3400.0, 5200.0, 7600.0, 10500.0 };
    constexpr std::array<double, 8> kMultiLines { 550.0, 850.0, 1300.0, 1030.0, 1070.0, 1800.0, 2950.0, 4050.0 };

    std::vector<float> makeMultiTone (double sr, size_t n, float amp)
    {
        std::vector<float> v (n, 0.0f);
        for (size_t k = 0; k < kMultiTones.size(); ++k)
        {
            const auto t = makeSine (sr, n, kMultiTones[k], amp, 0.37 * static_cast<double> (k));
            for (size_t i = 0; i < n; ++i)
                v[i] += t[i];
        }
        return v;
    }

    /** Spectral signature of one voicing on the multi-tone program: every tone level plus every intermod line (dB, floored). */
    std::vector<double> multiToneSignature (int type, float drive)
    {
        const double sr = 48000.0;
        const size_t settle = 12000, window = 48000;
        const auto in = makeMultiTone (sr, settle + window, 0.04f);
        const auto out = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, drive } }, in);
        std::vector<double> sig;
        for (const double f : kMultiTones)
            sig.push_back (std::max (-100.0, toneDb (out, sr, f, settle, window)));
        for (const double f : kMultiLines)
            sig.push_back (std::max (-100.0, toneDb (out, sr, f, settle, window)));
        return sig;
    }

    double rmsDistance (const std::vector<double>& a, const std::vector<double>& b)
    {
        double acc = 0.0;
        for (size_t i = 0; i < a.size(); ++i)
            acc += (a[i] - b[i]) * (a[i] - b[i]);
        return std::sqrt (acc / static_cast<double> (a.size()));
    }

    /** Small-signal gain (dB) of one voicing at one frequency, -40 dBFS in so the shaper is in its linear region. */
    double smallSignalDb (int type, float drive, double freq)
    {
        return steadyGainDb (48000.0, freq, dbToLin (-40.0), { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, drive } });
    }

    bool isPureAscii (const std::string& s)
    {
        for (const unsigned char c : s)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    }
}

// =================================================================================================
// T01: registry, parameter contract and defaults
// =================================================================================================
TEST_CASE ("Mr Boss T01 registry, 6-param contract, defaults and aliases", "[dsp][mrBoss][boss]")
{
    CHECK (allEffectTypes.size() == 46);
    CHECK (std::string (toString (EffectType::mrBoss)) == "mrBoss");
    CHECK (std::string (displayName (EffectType::mrBoss)) == "Mr Boss");
    CHECK_FALSE (std::string (describe (EffectType::mrBoss)).empty());
    CHECK (effectTypeFromString ("mrBoss") == EffectType::mrBoss);
    CHECK (effectTypeFromString ("mr_boss") == EffectType::mrBoss);
    CHECK (effectTypeFromString ("native:mr_boss") == EffectType::mrBoss);
    CHECK_FALSE (supportsSidechain (EffectType::mrBoss));

    bool listed = false;
    for (const auto t : allEffectTypes)
        listed = listed || t == EffectType::mrBoss;
    CHECK (listed);

    const auto& specs = paramSpecs (EffectType::mrBoss);
    REQUIRE (specs.size() == 6);
    const std::array<const char*, 6> ids { "type", "drive", "mix", "out_db", "oversample_4x", "active" };
    const std::array<float, 6> mins { 0.0f, 0.0f, 0.0f, -15.0f, 0.0f, 0.0f };
    const std::array<float, 6> maxs { 5.0f, 1.0f, 1.0f, 15.0f, 1.0f, 1.0f };
    const std::array<float, 6> defaults { 3.0f, 0.30f, 1.0f, 0.0f, 1.0f, 1.0f };
    for (size_t i = 0; i < specs.size(); ++i)
    {
        INFO (ids[i]);
        CHECK (std::string (specs[i].id) == ids[i]);
        CHECK (paramIndex (EffectType::mrBoss, ids[i]) == static_cast<int> (i));
        CHECK (specs[i].min == mins[i]);
        CHECK (specs[i].max == maxs[i]);
        CHECK (specs[i].defaultValue == Approx (defaults[i]));
    }
    CHECK (mb::typeIndex == 0);
    CHECK (mb::driveIndex == 1);
    CHECK (mb::mixIndex == 2);
    CHECK (mb::outDbIndex == 3);
    CHECK (mb::oversample4xIndex == 4);
    CHECK (mb::activeIndex == 5);
    CHECK (mb::paramCount == 6);
    CHECK (mb::typeCount == 6);
    CHECK (specs[mb::oversample4xIndex].toggle);
    CHECK (specs[mb::activeIndex].toggle);

    // TYPE is a stepped list of the six voicings in order, 3 = SILKY by default.
    REQUIRE (choiceCount (specs[mb::typeIndex]) == 6);
    for (int t = 0; t < 6; ++t)
        CHECK (choiceName (specs[mb::typeIndex], static_cast<float> (t)) == kTypeNames[static_cast<size_t> (t)]);
    CHECK (choiceName (specs[mb::typeIndex], specs[mb::typeIndex].defaultValue) == "SILKY");

    // A fresh instance starts on the defaults and reports 16 samples of latency (4x On).
    auto fx = createEffect (EffectType::mrBoss);
    REQUIRE (fx != nullptr);
    CHECK (fx->type() == EffectType::mrBoss);
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (fx->param (static_cast<int> (i)) == Approx (defaults[i]));
    CHECK (fx->latencySamples() == 16);
}

// =================================================================================================
// T02: unity at DRIVE 0 and clean OUT trim
// =================================================================================================
TEST_CASE ("Mr Boss T02 DRIVE 0 is clean unity for every voicing, with and without oversampling", "[dsp][mrBoss][boss]")
{
    for (const int os : { 1, 0 })
        for (int type = 0; type < 6; ++type)
        {
            INFO ("type " << kTypeNames[static_cast<size_t> (type)] << " os " << os);
            for (const double f : { 250.0, 1000.0, 4000.0, 8000.0 })
            {
                INFO ("freq " << f);
                const double g = steadyGainDb (48000.0, f, 0.25f,
                                               { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, 0.0f }, { mb::mixIndex, 1.0f },
                                                 { mb::outDbIndex, 0.0f }, { mb::oversample4xIndex, static_cast<float> (os) }, { mb::activeIndex, 1.0f } });
                CHECK (std::fabs (g) <= 0.05);
            }
        }

    // The signal is a clean copy: no harmonics are created at DRIVE 0.
    const auto in = makeSine (48000.0, 60000, 1000.0, 0.5f);
    const auto out = process (48000.0, { { mb::driveIndex, 0.0f }, { mb::typeIndex, 0.0f } }, in);
    CHECK (thdDb (out, 48000.0, 1000.0, 12000, 48000) < -90.0);
}

TEST_CASE ("Mr Boss T02 OUT is a clean linear trim from -15 to +15 dB with no hidden limiting", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    for (const int os : { 1, 0 })
        for (const float outDb : { -15.0f, -6.0f, 0.0f, 6.0f, 15.0f })
        {
            INFO ("out_db " << outDb << " os " << os);
            const double g = steadyGainDb (sr, 1000.0, 0.25f, { { mb::driveIndex, 0.0f }, { mb::outDbIndex, outDb }, { mb::oversample4xIndex, static_cast<float> (os) } });
            CHECK (std::fabs (g - static_cast<double> (outDb)) <= 0.05);
        }

    // OUT stays a plain multiplier after the saturation: the fundamental moves exactly by OUT at a driven setting too.
    const double ref = steadyGainDb (sr, 1000.0, 0.25f, { { mb::driveIndex, 0.7f }, { mb::typeIndex, 1.0f } });
    for (const float outDb : { -15.0f, -6.0f, 6.0f, 15.0f })
    {
        const double g = steadyGainDb (sr, 1000.0, 0.25f, { { mb::driveIndex, 0.7f }, { mb::typeIndex, 1.0f }, { mb::outDbIndex, outDb } });
        INFO ("driven out_db " << outDb);
        CHECK (std::fabs ((g - ref) - static_cast<double> (outDb)) <= 0.05);
    }

    // +15 dB on a loud sine is not limited or clipped: 0.9 * 5.62 = 5.06.
    auto loud = makeSine (sr, 24000, 1000.0, 0.9f);
    const auto out = process (sr, { { mb::driveIndex, 0.0f }, { mb::outDbIndex, 15.0f } }, loud);
    CHECK (peakOf (out, 12000) == Approx (0.9f * dbToLin (15.0)).epsilon (0.01));
    CHECK (allFinite (out));
}

// =================================================================================================
// T03: the six voicings
// =================================================================================================
TEST_CASE ("Mr Boss T03 each of the six TYPE voicings has its own spectral signature", "[dsp][mrBoss][boss]")
{
    // Broadband / multi-tone program: every pair of voicings differs clearly in tone levels and intermodulation.
    std::vector<std::vector<double>> sigs;
    for (int t = 0; t < 6; ++t)
        sigs.push_back (multiToneSignature (t, 0.7f));
    for (int a = 0; a < 6; ++a)
        for (int b = a + 1; b < 6; ++b)
        {
            INFO (kTypeNames[static_cast<size_t> (a)] << " vs " << kTypeNames[static_cast<size_t> (b)]);
            CHECK (rmsDistance (sigs[static_cast<size_t> (a)], sigs[static_cast<size_t> (b)]) > 1.0);
        }

    // Sine program: the harmonic fingerprint (H2..H5 relative to the fundamental) also separates them.
    const double sr = 48000.0;
    const size_t settle = 12000, window = 48000;
    const auto in = makeSine (sr, settle + window, 1000.0, 0.3f);
    std::vector<std::vector<double>> harmonics;
    for (int t = 0; t < 6; ++t)
    {
        const auto out = process (sr, { { mb::typeIndex, static_cast<float> (t) }, { mb::driveIndex, 0.7f } }, in);
        REQUIRE (allFinite (out));
        std::vector<double> h;
        for (int k = 2; k <= 5; ++k)
            h.push_back (harmonicDbc (out, sr, 1000.0, k, settle, window));
        harmonics.push_back (h);
    }
    for (int a = 0; a < 6; ++a)
        for (int b = a + 1; b < 6; ++b)
        {
            INFO (kTypeNames[static_cast<size_t> (a)] << " vs " << kTypeNames[static_cast<size_t> (b)] << " harmonic fingerprint");
            CHECK (rmsDistance (harmonics[static_cast<size_t> (a)], harmonics[static_cast<size_t> (b)]) > 0.5);
        }
}

TEST_CASE ("Mr Boss T03 harmonic character: odd-only CRUNCHY, even-rich SILKY and EDGY, touch-sensitive BREAKY", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    const size_t settle = 12000, window = 48000;
    const auto in = makeSine (sr, settle + window, 1000.0, 0.3f);
    auto harmonicsOf = [&] (int type, float drive, const std::vector<float>& src, int k)
    {
        const auto out = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, drive } }, src);
        return harmonicDbc (out, sr, 1000.0, k, settle, window);
    };

    // CRUNCHY is a symmetric clip: dense odd harmonics, no even ones.
    const double crunchyH2 = harmonicsOf (mb::typeCrunchy, 0.7f, in, 2);
    const double crunchyH3 = harmonicsOf (mb::typeCrunchy, 0.7f, in, 3);
    INFO ("crunchy H2 " << crunchyH2 << " H3 " << crunchyH3);
    CHECK (crunchyH3 > -40.0);
    CHECK (crunchyH2 < crunchyH3 - 40.0);

    // SILKY (biased soft clip) and EDGY (asymmetric hard knee) add even harmonics.
    const double silkyH2 = harmonicsOf (mb::typeSilky, 0.7f, in, 2);
    const double edgyH2 = harmonicsOf (mb::typeEdgy, 0.7f, in, 2);
    INFO ("silky H2 " << silkyH2 << " edgy H2 " << edgyH2);
    CHECK (silkyH2 > -55.0);
    CHECK (edgyH2 > -55.0);
    CHECK (silkyH2 > crunchyH2 + 30.0);
    CHECK (edgyH2 > crunchyH2 + 30.0);
    // BASSY and DUSTY carry the same kind of even-harmonic bias.
    CHECK (harmonicsOf (mb::typeBassy, 0.7f, in, 2) > crunchyH2 + 30.0);
    CHECK (harmonicsOf (mb::typeDusty, 0.7f, in, 2) > crunchyH2 + 30.0);

    // BREAKY is touch sensitive: soft playing at moderate DRIVE stays clean, hard playing at high DRIVE breaks up.
    const auto soft = makeSine (sr, settle + window, 1000.0, dbToLin (-40.0));
    const auto hard = makeSine (sr, settle + window, 1000.0, 0.5f);
    const auto thdOf = [&] (int type, float drive, const std::vector<float>& src)
    {
        const auto out = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, drive } }, src);
        return thdDb (out, sr, 1000.0, settle, window);
    };
    const double breakySoft = thdOf (mb::typeBreaky, 0.5f, soft);
    const double breakyHard = thdOf (mb::typeBreaky, 0.5f, hard);
    const double breakyLowDrive = thdOf (mb::typeBreaky, 0.1f, hard);
    const double breakyHighDrive = thdOf (mb::typeBreaky, 0.9f, hard);
    INFO ("breaky soft " << breakySoft << " hard " << breakyHard << " lowDrive " << breakyLowDrive << " highDrive " << breakyHighDrive);
    CHECK (breakySoft < -70.0);
    CHECK (breakyHard > breakySoft + 30.0);
    CHECK (breakyHighDrive > breakyLowDrive + 6.0);
}

TEST_CASE ("Mr Boss T03 tonal tilt: EDGY presence, SILKY air, BASSY low-end weight, DUSTY high-frequency damping", "[dsp][mrBoss][boss]")
{
    const float drive = 0.8f;
    std::array<double, 6> low {}, mid {}, presence {}, air {};
    for (int t = 0; t < 6; ++t)
    {
        low[static_cast<size_t> (t)]      = smallSignalDb (t, drive, 100.0);
        mid[static_cast<size_t> (t)]      = smallSignalDb (t, drive, 1000.0);
        presence[static_cast<size_t> (t)] = smallSignalDb (t, drive, 3000.0);
        air[static_cast<size_t> (t)]      = smallSignalDb (t, drive, 10000.0);
    }
    auto lowTilt = [&] (int t) { return low[static_cast<size_t> (t)] - mid[static_cast<size_t> (t)]; };
    auto presenceTilt = [&] (int t) { return presence[static_cast<size_t> (t)] - mid[static_cast<size_t> (t)]; };
    auto airTilt = [&] (int t) { return air[static_cast<size_t> (t)] - mid[static_cast<size_t> (t)]; };

    // BASSY has the most low-end weight and is warm (net boost under 120 Hz).
    CHECK (lowTilt (mb::typeBassy) > 0.0);
    for (int t = 0; t < 6; ++t)
        if (t != mb::typeBassy)
        {
            INFO ("low tilt vs " << kTypeNames[static_cast<size_t> (t)]);
            CHECK (lowTilt (mb::typeBassy) > lowTilt (t) + 1.0);
        }

    // EDGY pushes the upper mids / presence harder than any other voicing.
    CHECK (presenceTilt (mb::typeEdgy) > 1.5);
    for (int t = 0; t < 6; ++t)
        if (t != mb::typeEdgy)
        {
            INFO ("presence tilt vs " << kTypeNames[static_cast<size_t> (t)]);
            CHECK (presenceTilt (mb::typeEdgy) > presenceTilt (t) + 1.0);
        }

    // SILKY keeps an airy top; DUSTY is a vintage, high-frequency-damped voicing.
    CHECK (airTilt (mb::typeSilky) > 0.0);
    CHECK (airTilt (mb::typeDusty) < -3.0);
    CHECK (airTilt (mb::typeSilky) > airTilt (mb::typeDusty) + 6.0);
    for (int t = 0; t < 6; ++t)
        if (t != mb::typeDusty)
        {
            INFO ("air tilt vs " << kTypeNames[static_cast<size_t> (t)]);
            CHECK (airTilt (mb::typeDusty) < airTilt (t));
        }
}

TEST_CASE ("Mr Boss T03 DRIVE is level matched: RMS of a -12 dBFS program stays within 2 dB for every voicing", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    const size_t settle = 12000, window = 36000;
    const auto in = makeProgram (sr, settle + window);
    const double rmsIn = rmsOf (in, settle, settle + window);
    for (int t = 0; t < 6; ++t)
        for (const float drive : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
        {
            INFO (kTypeNames[static_cast<size_t> (t)] << " drive " << drive);
            const auto out = process (sr, { { mb::typeIndex, static_cast<float> (t) }, { mb::driveIndex, drive } }, in);
            REQUIRE (allFinite (out));
            const double diffDb = linToDb (rmsOf (out, settle, settle + window)) - linToDb (rmsIn);
            CHECK (std::fabs (diffDb) <= 2.0);
        }
}

TEST_CASE ("Mr Boss T03 asymmetric voicings keep DC offset below -90 dBFS", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    const size_t settle = static_cast<size_t> (sr), window = static_cast<size_t> (sr);
    for (const int os : { 1, 0 })
        for (int t = 0; t < 6; ++t)
            for (const float drive : { 0.5f, 1.0f })
                for (const float amp : { 0.05f, 0.5f })
                {
                    INFO (kTypeNames[static_cast<size_t> (t)] << " drive " << drive << " amp " << amp << " os " << os);
                    const auto in = makeSine (sr, settle + window, 1000.0, amp);
                    const auto out = process (sr, { { mb::typeIndex, static_cast<float> (t) }, { mb::driveIndex, drive },
                                                    { mb::oversample4xIndex, static_cast<float> (os) } }, in);
                    REQUIRE (allFinite (out));
                    CHECK (linToDb (std::fabs (meanOf (out, settle, settle + window))) < -90.0);
                }
}

TEST_CASE ("Mr Boss T03 switching TYPE while playing is smooth, click-free and finite", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    const float amp = 0.3f;

    // Steady-state step sizes of every voicing set the reference for a "normal" sample-to-sample change.
    float steadyStep = 0.0f;
    const auto src = makeSine (sr, 96000, 700.0, amp);
    for (int t = 0; t < 6; ++t)
    {
        const auto out = process (sr, { { mb::typeIndex, static_cast<float> (t) }, { mb::driveIndex, 0.6f } }, src);
        steadyStep = std::max (steadyStep, maxStep (out, 12000, out.size()));
    }
    REQUIRE (steadyStep > 0.0f);

    for (const int block : { 64, 480 })
    {
        auto fx = makeFx (sr, { { mb::typeIndex, 0.0f }, { mb::driveIndex, 0.6f } });
        auto l = src;
        auto r = src;
        const int seg = 4096;
        int type = 0;
        for (int pos = 0; pos + block <= static_cast<int> (l.size()); pos += block)
        {
            if (pos > 0 && pos % (seg - seg % block) == 0)
            {
                type = (type + 1) % 6;
                fx->setParam (mb::typeIndex, static_cast<float> (type));
            }
            fx->process (l.data() + pos, r.data() + pos, block, nullptr, nullptr, 120.0);
        }
        INFO ("block " << block << " steady step " << steadyStep << " switching step " << maxStep (l, 12000, l.size()));
        REQUIRE (allFinite (l));
        CHECK (maxStep (l, 12000, l.size()) < 2.0f * steadyStep);
        CHECK (peakOf (l) < 2.0f);
        CHECK (l == r);   // both channels stay identical through the voicing crossfades
    }

    // A fresh instance on every TYPE reports it through telemetry once it has rendered.
    for (int t = 0; t < 6; ++t)
    {
        auto fx = makeFx (sr, { { mb::typeIndex, static_cast<float> (t) } });
        auto l = makeSine (sr, 512, 500.0, 0.2f);
        auto r = l;
        runBlocks (*fx, l, r);
        CHECK (mb::readTelemetry (*fx).type == t);
    }
}

// =================================================================================================
// T04: 4x oversampling, PDC and phase-locked MIX
// =================================================================================================
TEST_CASE ("Mr Boss T04 4x oversampling reports 16 samples and the impulse lands exactly there", "[dsp][mrBoss][boss]")
{
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        INFO ("sr " << sr);
        // 4x on: 16 samples at every host rate (matches the polyphase round trip).
        {
            auto fx = makeFx (sr, { { mb::driveIndex, 0.0f }, { mb::oversample4xIndex, 1.0f } });
            CHECK (fx->latencySamples() == 16);
            std::vector<float> l (4096, 0.0f), r;
            l[100] = 1.0f;
            r = l;
            runBlocks (*fx, l, r);
            REQUIRE (allFinite (l));
            CHECK (findPeakIndex (l) == 100 + fx->latencySamples());
            CHECK (peakOf (l) > 0.8f);
            CHECK (l == r);
        }
        // 1x: no latency, the impulse is where it was.
        {
            auto fx = makeFx (sr, { { mb::driveIndex, 0.0f }, { mb::oversample4xIndex, 0.0f } });
            CHECK (fx->latencySamples() == 0);
            std::vector<float> l (4096, 0.0f), r;
            l[100] = 1.0f;
            r = l;
            runBlocks (*fx, l, r);
            CHECK (findPeakIndex (l) == 100);
            CHECK (peakOf (l) > 0.95f);
        }
    }

    // The reported latency follows the toggle live.
    auto fx = makeFx();
    CHECK (fx->latencySamples() == 16);
    fx->setParam (mb::oversample4xIndex, 0.0f);
    CHECK (fx->latencySamples() == 0);
    fx->setParam (mb::oversample4xIndex, 1.0f);
    CHECK (fx->latencySamples() == 16);
}

TEST_CASE ("Mr Boss T04 MIX 0 percent nulls against the PDC-aligned dry below -110 dBFS", "[dsp][mrBoss][boss]")
{
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
        for (const int os : { 1, 0 })
            for (const int type : { 0, 3 })
            {
                INFO ("sr " << sr << " os " << os << " type " << type);
                const auto in = makeMultiTone (sr, 30000, 0.05f);
                const int lat = os == 1 ? 16 : 0;
                const auto out = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, 1.0f }, { mb::mixIndex, 0.0f },
                                                { mb::oversample4xIndex, static_cast<float> (os) } }, in);
                REQUIRE (allFinite (out));
                const float err = maxDiffAgainstDelayed (out, in, lat);
                INFO ("null error " << linToDb (err) << " dBFS");
                CHECK (linToDb (err) < -110.0);
                // The first `lat` samples are the (silent) delay line.
                CHECK (peakOf (out, 0, static_cast<size_t> (lat)) == 0.0f);
            }
}

TEST_CASE ("Mr Boss T04 MIX is phase locked: 50 percent is the exact average of dry and wet, no comb cancellation", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    const size_t settle = 12000, window = 48000;

    // At DRIVE 0 the wet path is a clean, latency-matched copy, so a 50 percent blend must not dip anywhere.
    for (const int os : { 1, 0 })
        for (const double f : { 500.0, 1000.0, 2000.0, 4000.0, 8000.0 })
        {
            INFO ("os " << os << " freq " << f);
            const double g = steadyGainDb (sr, f, 0.25f, { { mb::driveIndex, 0.0f }, { mb::mixIndex, 0.5f }, { mb::oversample4xIndex, static_cast<float> (os) } });
            CHECK (std::fabs (g) <= 0.15);
        }

    // The dry path is delayed by exactly the wet latency: wet minus delayed dry is tiny at DRIVE 0 (4x).
    {
        const auto in = makeSine (sr, settle + window, 1000.0, 0.25f);
        const auto wet = process (sr, { { mb::driveIndex, 0.0f }, { mb::mixIndex, 1.0f } }, in);
        float onTime = 0.0f, early = 0.0f, late = 0.0f;
        for (size_t i = settle; i < settle + window; ++i)
        {
            onTime = std::max (onTime, std::fabs (wet[i] - in[i - 16]));
            early  = std::max (early, std::fabs (wet[i] - in[i - 15]));
            late   = std::max (late, std::fabs (wet[i] - in[i - 17]));
        }
        INFO ("on time " << onTime << " early " << early << " late " << late);
        CHECK (linToDb (onTime) < -60.0);
        CHECK (early > 10.0f * onTime);
        CHECK (late > 10.0f * onTime);
    }

    // Driven: out(mix = x) = (1 - x) * out(0) + x * out(1) for every sample, with the dry aligned to the wet.
    for (const int os : { 1, 0 })
        for (const int type : { 0, 2, 4 })
        {
            INFO ("blend identity: os " << os << " type " << type);
            const auto in = makeProgram (sr, 30000);
            const auto dry = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, 0.8f }, { mb::mixIndex, 0.0f },
                                            { mb::oversample4xIndex, static_cast<float> (os) } }, in);
            const auto wet = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, 0.8f }, { mb::mixIndex, 1.0f },
                                            { mb::oversample4xIndex, static_cast<float> (os) } }, in);
            const auto half = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, 0.8f }, { mb::mixIndex, 0.5f },
                                             { mb::oversample4xIndex, static_cast<float> (os) } }, in);
            const auto quarter = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, 0.8f }, { mb::mixIndex, 0.25f },
                                                { mb::oversample4xIndex, static_cast<float> (os) } }, in);
            float e50 = 0.0f, e25 = 0.0f;
            for (size_t i = 0; i < in.size(); ++i)
            {
                e50 = std::max (e50, std::fabs (half[i] - 0.5f * (dry[i] + wet[i])));
                e25 = std::max (e25, std::fabs (quarter[i] - (0.75f * dry[i] + 0.25f * wet[i])));
            }
            CHECK (e50 < 1.0e-5f);
            CHECK (e25 < 1.0e-5f);
        }
}

TEST_CASE ("Mr Boss T04 oversampling measurably reduces aliasing of a driven 11 kHz sine", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    const size_t settle = 12000, window = 48000;
    const auto in = makeSine (sr, settle + window, 11000.0, 0.5f);

    for (const int type : { mb::typeEdgy, mb::typeBreaky, mb::typeSilky })
    {
        auto aliasPower = [&] (int os)
        {
            const auto out = process (sr, { { mb::typeIndex, static_cast<float> (type) }, { mb::driveIndex, 1.0f },
                                            { mb::oversample4xIndex, static_cast<float> (os) } }, in);
            REQUIRE (allFinite (out));
            // Odd harmonics of 11 kHz fold back to 15 kHz (3rd), 7 kHz (5th), 19 kHz (7th) and 3 kHz (9th).
            double acc = 0.0;
            for (const double f : { 15000.0, 7000.0, 19000.0, 3000.0 })
            {
                const double a = toneAmp (out, sr, f, settle, window);
                acc += a * a;
            }
            return std::make_pair (10.0 * std::log10 (std::max (acc, 1.0e-24)), toneDb (out, sr, 11000.0, settle, window));
        };
        const auto [alias1x, fund1x] = aliasPower (0);
        const auto [alias4x, fund4x] = aliasPower (1);
        INFO (kTypeNames[static_cast<size_t> (type)] << ": alias 1x " << alias1x << " dB, 4x " << alias4x << " dB");
        CHECK (alias1x > alias4x + 12.0);
        // The wanted tone survives either way and the two modes sound the same where it matters.
        CHECK (std::fabs (fund1x - fund4x) < 3.0);
        CHECK (fund4x > -12.0);
    }
}

// =================================================================================================
// T05: click-free 10 ms true bypass
// =================================================================================================
TEST_CASE ("Mr Boss T05 ACTIVE toggled 1 -> 0 -> 1 is smooth, finite and click-free", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;
    const std::vector<std::vector<std::pair<int, float>>> setups {
        { { mb::typeIndex, 0.0f }, { mb::driveIndex, 1.0f }, { mb::outDbIndex, 12.0f } },
        { { mb::typeIndex, 3.0f }, { mb::driveIndex, 0.3f }, { mb::oversample4xIndex, 0.0f } },
    };
    for (const auto& setup : setups)
        for (const int block : { 32, 480 })
        {
            auto fx = makeFxFrom (sr, setup);
            const size_t total = 36000;
            const auto src = makeSine (sr, total, 440.0, 0.3f);
            auto l = src;
            auto r = src;
            // Phases: active until 12000, bypassed 12000..24000, active again afterwards.
            const size_t off = 12000, on = 24000;
            size_t pos = 0;
            while (pos < total)
            {
                const size_t chunk = std::min<size_t> (static_cast<size_t> (block), total - pos);
                const float want = (pos >= off && pos < on) ? 0.0f : 1.0f;
                fx->setParam (mb::activeIndex, want);
                fx->process (l.data() + pos, r.data() + pos, static_cast<int> (chunk), nullptr, nullptr, 120.0);
                pos += chunk;
            }
            REQUIRE (allFinite (l));

            const float steady = std::max (maxStep (l, 4000, off), maxStep (l, on + 2000, total));
            const float xfade = maxStep (l, off - 2, off + 1200);
            const float xfade2 = maxStep (l, on - 2, on + 1200);
            INFO ("block " << block << " steady " << steady << " off-xfade " << xfade << " on-xfade " << xfade2);
            CHECK (xfade < steady * 1.5f + 0.01f);
            CHECK (xfade2 < steady * 1.5f + 0.01f);
            CHECK (peakOf (l) < 20.0f);

            // Settled bypass is the exact PDC-aligned dry, whatever DRIVE and OUT were.
            const int lat = fx->latencySamples();
            const float nullErrEnd = [&]
            {
                float m = 0.0f;
                for (size_t i = off + 520; i < on; ++i)
                    m = std::max (m, std::fabs (l[i] - src[i - static_cast<size_t> (lat)]));
                return m;
            }();
            CHECK (linToDb (nullErrEnd) < -110.0);

            // Back on: the output rejoins an instance that never left ACTIVE (the wet path keeps running while bypassed).
            auto ref = makeFxFrom (sr, setup);
            auto rl = src;
            auto rr = src;
            runBlocks (*ref, rl, rr, block);
            float rejoin = 0.0f;
            for (size_t i = on + 520; i < total; ++i)
                rejoin = std::max (rejoin, std::fabs (l[i] - rl[i]));
            CHECK (linToDb (rejoin) < -100.0);
        }
}

TEST_CASE ("Mr Boss T05 bypassed from the start is an exact PDC-aligned dry null at DRIVE 100 percent and OUT +12 dB", "[dsp][mrBoss][boss]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const int os : { 1, 0 })
        {
            INFO ("sr " << sr << " os " << os);
            const auto in = makeMultiTone (sr, 30000, 0.05f);
            const int lat = os == 1 ? 16 : 0;
            const auto out = process (sr, { { mb::typeIndex, 0.0f }, { mb::driveIndex, 1.0f }, { mb::mixIndex, 1.0f }, { mb::outDbIndex, 12.0f },
                                            { mb::oversample4xIndex, static_cast<float> (os) }, { mb::activeIndex, 0.0f } }, in);
            REQUIRE (allFinite (out));
            const float err = maxDiffAgainstDelayed (out, in, lat);
            INFO ("null error " << linToDb (err) << " dBFS");
            CHECK (linToDb (err) < -110.0);
            auto probe = makeFx (sr, { { mb::activeIndex, 0.0f } });
            CHECK_FALSE (mb::readTelemetry (*probe).active);
        }

    // Bypass keeps reporting the same latency, so toggling never shifts a host's compensation.
    auto fx = makeFx (48000.0, { { mb::activeIndex, 0.0f } });
    CHECK (fx->latencySamples() == 16);
    fx->setParam (mb::activeIndex, 1.0f);
    CHECK (fx->latencySamples() == 16);
}

// =================================================================================================
// T06: factory presets
// =================================================================================================
TEST_CASE ("Mr Boss T06 factory presets are 18 valid rows, level matched, finite and never clip a -12 dBFS sine", "[dsp][mrBoss][boss][presets]")
{
    const auto& bank = builtInPresets (EffectType::mrBoss);
    const auto& specs = paramSpecs (EffectType::mrBoss);
    REQUIRE (bank.size() == 18);
    REQUIRE (specs.size() == 6);

    std::map<std::string, size_t> groups;
    std::vector<std::string> groupOrder;
    std::set<std::string> ids, names;
    std::set<std::vector<float>> vectors;
    const double sr = 48000.0;
    const size_t settle = 12000, window = 36000;
    const auto sine = makeSine (sr, settle + window, 1000.0, dbToLin (-12.0));
    const auto program = makeProgram (sr, settle + window);
    const double sineRms = rmsOf (sine, settle, settle + window);
    const double programRms = rmsOf (program, settle, settle + window);

    for (const auto& p : bank)
    {
        INFO (p.id << " (" << p.name << ")");
        CHECK (ids.insert (p.id).second);
        CHECK (names.insert (p.name).second);
        CHECK (p.id.rfind ("mrBoss", 0) == 0);
        CHECK (isPureAscii (p.name));
        CHECK (isPureAscii (p.description));
        CHECK (isPureAscii (p.group));
        CHECK_FALSE (p.description.empty());
        CHECK (p.pairWith.empty());
        CHECK_FALSE (p.sendDb.has_value());
        ++groups[p.group];
        if (groupOrder.empty() || groupOrder.back() != p.group)
            groupOrder.push_back (p.group);

        REQUIRE (p.params.size() == 6);   // every row states every parameter
        for (const auto& [pid, value] : p.params)
        {
            const int idx = paramIndex (EffectType::mrBoss, pid);
            REQUIRE (idx >= 0);
            CHECK (std::isfinite (value));
            CHECK (value >= specs[static_cast<size_t> (idx)].min);
            CHECK (value <= specs[static_cast<size_t> (idx)].max);
        }
        const auto vals = valuesFor (EffectType::mrBoss, p);
        REQUIRE (vals.size() == 6);
        CHECK (vectors.insert (vals).second);
        CHECK (vals[mb::typeIndex] == std::round (vals[mb::typeIndex]));
        CHECK (vals[mb::activeIndex] == 1.0f);

        // Every preset renders finite audio, never clips a -12 dBFS sine, and holds its level.
        const auto s = process (sr, { { mb::typeIndex, vals[0] }, { mb::driveIndex, vals[1] }, { mb::mixIndex, vals[2] },
                                      { mb::outDbIndex, vals[3] }, { mb::oversample4xIndex, vals[4] }, { mb::activeIndex, vals[5] } }, sine);
        CHECK (allFinite (s));
        CHECK (peakOf (s, settle) < 1.0f);
        CHECK (peakOf (s, settle) > 0.1f);
        CHECK (std::fabs (linToDb (rmsOf (s, settle, settle + window)) - linToDb (sineRms)) <= 5.0);

        const auto pr = process (sr, { { mb::typeIndex, vals[0] }, { mb::driveIndex, vals[1] }, { mb::mixIndex, vals[2] },
                                       { mb::outDbIndex, vals[3] }, { mb::oversample4xIndex, vals[4] }, { mb::activeIndex, vals[5] } }, program);
        CHECK (allFinite (pr));
        CHECK (peakOf (pr, settle) < 1.0f);
        CHECK (std::fabs (linToDb (rmsOf (pr, settle, settle + window)) - linToDb (programRms)) <= 5.0);
    }
    CHECK (ids.size() == 18);

    const std::map<std::string, size_t> expectedGroups { { "Default", 1 }, { "Vocals", 6 }, { "Drums", 4 }, { "Bass", 2 }, { "Guitars", 3 }, { "Keys", 2 } };
    CHECK (groups == expectedGroups);
    CHECK (groupOrder == std::vector<std::string> { "Default", "Vocals", "Drums", "Bass", "Guitars", "Keys" });

    // Init - Default is the neutral reset: it equals the effect's own defaults.
    EffectType foundType = EffectType::eq;
    const auto* init = findBuiltInPreset ("mrBossInitDefault", &foundType);
    REQUIRE (init != nullptr);
    CHECK (foundType == EffectType::mrBoss);
    CHECK (bank.front().id == "mrBossInitDefault");
    const auto iv = valuesFor (EffectType::mrBoss, *init);
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (iv[i] == Approx (specs[i].defaultValue));
}

// =================================================================================================
// T07: telemetry
// =================================================================================================
TEST_CASE ("Mr Boss T07 telemetry reports finite, sensible levels, activity and state", "[dsp][mrBoss][boss]")
{
    const double sr = 48000.0;

    // A different effect never aliases as Mr Boss: the default snapshot comes back.
    {
        auto other = createEffect (EffectType::saturator);
        const auto t = mb::readTelemetry (*other);
        CHECK (t.inputRms == 0.0f);
        CHECK (t.outputPeak == 0.0f);
        CHECK (t.driveActivity == 0.0f);
    }

    // Before any audio: zeros plus the configured state.
    {
        auto fx = makeFx (sr, { { mb::typeIndex, 5.0f }, { mb::oversample4xIndex, 0.0f } });
        const auto t = mb::readTelemetry (*fx);
        CHECK (t.inputRms == 0.0f);
        CHECK (t.inputPeak == 0.0f);
        CHECK (t.outputRms == 0.0f);
        CHECK (t.outputPeak == 0.0f);
        CHECK (t.driveActivity == 0.0f);
        CHECK (t.type == 5);
        CHECK_FALSE (t.oversample4x);
        CHECK (t.active);
    }

    const float amp = dbToLin (-12.0);
    auto run = [&] (ParamList params, int blocks = 40)
    {
        auto fx = makeFx (sr, params);
        for (int b = 0; b < blocks; ++b)
        {
            auto l = makeSine (sr, 480, 1000.0, amp, kTwoPi * 1000.0 * static_cast<double> (b * 480) / sr);
            auto r = l;
            fx->process (l.data(), r.data(), 480, nullptr, nullptr, 120.0);
        }
        return mb::readTelemetry (*fx);
    };

    const auto driven = run ({ { mb::typeIndex, 1.0f }, { mb::driveIndex, 1.0f } });
    CHECK (std::isfinite (driven.inputRms));
    CHECK (std::isfinite (driven.inputPeak));
    CHECK (std::isfinite (driven.outputRms));
    CHECK (std::isfinite (driven.outputPeak));
    CHECK (std::isfinite (driven.driveActivity));
    CHECK (driven.inputRms == Approx (amp / std::sqrt (2.0f)).epsilon (0.02));
    CHECK (driven.inputPeak == Approx (amp).epsilon (0.02));
    CHECK (driven.outputRms > 0.05f);
    CHECK (driven.outputPeak > driven.outputRms);
    CHECK (driven.outputPeak < 1.0f);
    CHECK (driven.driveActivity > 0.1f);
    CHECK (driven.driveActivity <= 1.0f);
    CHECK (driven.type == 1);
    CHECK (driven.oversample4x);
    CHECK (driven.active);

    // DRIVE 0 adds nothing; more DRIVE shows more activity.
    const auto clean = run ({ { mb::driveIndex, 0.0f } });
    const auto mild = run ({ { mb::driveIndex, 0.3f } });
    CHECK (clean.driveActivity < 0.05f);
    CHECK (mild.driveActivity > clean.driveActivity);
    CHECK (driven.driveActivity > mild.driveActivity);

    // Bypass: no activity, the output follows the input, the state flag says so.
    const auto bypassed = run ({ { mb::driveIndex, 1.0f }, { mb::activeIndex, 0.0f } });
    CHECK (bypassed.driveActivity == 0.0f);
    CHECK_FALSE (bypassed.active);
    CHECK (bypassed.outputRms == Approx (bypassed.inputRms).epsilon (0.02));

    // 1x state, silence.
    const auto plain = run ({ { mb::oversample4xIndex, 0.0f } });
    CHECK_FALSE (plain.oversample4x);
    {
        auto fx = makeFx (sr);
        std::vector<float> l (480, 0.0f), r (480, 0.0f);
        for (int b = 0; b < 4; ++b)
            fx->process (l.data(), r.data(), 480, nullptr, nullptr, 120.0);
        const auto t = mb::readTelemetry (*fx);
        CHECK (t.inputRms == 0.0f);
        CHECK (t.outputPeak == 0.0f);
        CHECK (t.driveActivity == 0.0f);
    }
}

// =================================================================================================
// T08: stress, block sizes, sample rates, reset and hostile input
// =================================================================================================
TEST_CASE ("Mr Boss T08 block size never changes the audio and every output stays finite", "[dsp][mrBoss][boss][stress]")
{
    const double sr = 48000.0;
    const auto src = makeProgram (sr, 24000);
    for (const int os : { 1, 0 })
    {
        const ParamList params { { mb::typeIndex, 2.0f }, { mb::driveIndex, 0.8f }, { mb::mixIndex, 0.7f }, { mb::outDbIndex, -2.0f },
                                 { mb::oversample4xIndex, static_cast<float> (os) } };
        const auto reference = process (sr, params, src, 256);
        REQUIRE (allFinite (reference));
        for (const int block : { 1, 13, 64, 256, 1024 })
        {
            INFO ("os " << os << " block " << block);
            const auto out = process (sr, params, src, block);
            REQUIRE (allFinite (out));
            float worst = 0.0f;
            for (size_t i = 0; i < out.size(); ++i)
                worst = std::max (worst, std::fabs (out[i] - reference[i]));
            CHECK (worst < 1.0e-6f);
        }
    }
}

TEST_CASE ("Mr Boss T08 sample rate changes, reset and determinism", "[dsp][mrBoss][boss][stress]")
{
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        INFO ("sr " << sr);
        auto fx = makeFx (sr, { { mb::driveIndex, 0.6f } });
        const auto src = makeProgram (sr, 20000);

        auto a = src;
        auto ar = src;
        runBlocks (*fx, a, ar, 333);
        REQUIRE (allFinite (a));
        CHECK (peakOf (a, 4000) > 0.05f);
        CHECK (peakOf (a) < 1.0f);

        // reset() restores the exact starting state: the same input renders the same audio again.
        fx->reset();
        auto b = src;
        auto br = src;
        runBlocks (*fx, b, br, 333);
        CHECK (a == b);
        CHECK (ar == br);

        // A tail after a loud burst is cleared by reset: silence in, exact silence out.
        fx->reset();
        std::vector<float> zl (4096, 0.0f), zr (4096, 0.0f);
        runBlocks (*fx, zl, zr, 512);
        CHECK (peakOf (zl) == 0.0f);
        CHECK (peakOf (zr) == 0.0f);

        // Latency and unity hold at every rate.
        CHECK (fx->latencySamples() == 16);
        const double g = steadyGainDb (sr, 1000.0, 0.25f, { { mb::driveIndex, 0.0f } });
        CHECK (std::fabs (g) <= 0.05);
    }

    // Re-preparing the same instance at a new rate keeps it healthy.
    auto fx = createEffect (EffectType::mrBoss);
    for (const double sr : { 44100.0, 96000.0, 48000.0 })
    {
        fx->prepare (sr, 256);
        fx->reset();
        auto l = makeSine (sr, 9600, 440.0, 0.4f);
        auto r = l;
        runBlocks (*fx, l, r);
        CHECK (allFinite (l));
        CHECK (peakOf (l) > 0.1f);
    }

    // Channels are independent: a signal on the left leaves a silent right channel exactly silent.
    auto stereo = makeFx (48000.0, { { mb::driveIndex, 1.0f }, { mb::typeIndex, 0.0f } });
    auto sl = makeSine (48000.0, 9600, 300.0, 0.5f);
    std::vector<float> sr0 (sl.size(), 0.0f);
    runBlocks (*stereo, sl, sr0);
    CHECK (peakOf (sl, 2000) > 0.1f);
    CHECK (peakOf (sr0) == 0.0f);
}

TEST_CASE ("Mr Boss T08 invalid, NaN, infinite and out-of-range values are clamped safely", "[dsp][mrBoss][boss][stress]")
{
    const double sr = 48000.0;
    auto fx = makeFx (sr);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Non-finite values are ignored: the previous value survives.
    fx->setParam (mb::driveIndex, 0.6f);
    fx->setParam (mb::driveIndex, nan);
    CHECK (fx->param (mb::driveIndex) == 0.6f);
    fx->setParam (mb::driveIndex, inf);
    CHECK (fx->param (mb::driveIndex) == 0.6f);
    fx->setParam (mb::driveIndex, -inf);
    CHECK (fx->param (mb::driveIndex) == 0.6f);

    // Out-of-range values clamp to the spec limits.
    fx->setParam (mb::typeIndex, 99.0f);          CHECK (fx->param (mb::typeIndex) == 5.0f);
    fx->setParam (mb::typeIndex, -4.0f);          CHECK (fx->param (mb::typeIndex) == 0.0f);
    fx->setParam (mb::driveIndex, 9.0f);          CHECK (fx->param (mb::driveIndex) == 1.0f);
    fx->setParam (mb::driveIndex, -9.0f);         CHECK (fx->param (mb::driveIndex) == 0.0f);
    fx->setParam (mb::mixIndex, 3.0f);            CHECK (fx->param (mb::mixIndex) == 1.0f);
    fx->setParam (mb::mixIndex, -3.0f);           CHECK (fx->param (mb::mixIndex) == 0.0f);
    fx->setParam (mb::outDbIndex, 500.0f);        CHECK (fx->param (mb::outDbIndex) == 15.0f);
    fx->setParam (mb::outDbIndex, -500.0f);       CHECK (fx->param (mb::outDbIndex) == -15.0f);
    fx->setParam (mb::oversample4xIndex, 7.0f);   CHECK (fx->param (mb::oversample4xIndex) == 1.0f);
    fx->setParam (mb::oversample4xIndex, -7.0f);  CHECK (fx->param (mb::oversample4xIndex) == 0.0f);
    fx->setParam (mb::activeIndex, 7.0f);         CHECK (fx->param (mb::activeIndex) == 1.0f);
    fx->setParam (mb::activeIndex, -7.0f);        CHECK (fx->param (mb::activeIndex) == 0.0f);

    // Bad indices do nothing.
    fx->setParam (-1, 1.0f);
    fx->setParam (6, 1.0f);
    fx->setParam (1000, 1.0f);

    // The worst corner still renders finite audio, in both modes.
    for (const int os : { 1, 0 })
    {
        fx->setParam (mb::typeIndex, 99.0f);
        fx->setParam (mb::driveIndex, 99.0f);
        fx->setParam (mb::mixIndex, 99.0f);
        fx->setParam (mb::outDbIndex, 500.0f);
        fx->setParam (mb::oversample4xIndex, static_cast<float> (os));
        fx->setParam (mb::activeIndex, 1.0f);
        fx->reset();
        auto l = makeSine (sr, 9600, 440.0, 0.9f);
        auto r = l;
        runBlocks (*fx, l, r);
        CHECK (allFinite (l));
        CHECK (allFinite (r));
        CHECK (peakOf (l) <= 16.0f);
    }

    // Hostile audio (NaN, infinities, huge values) is sanitised: the output is always finite and bounded.
    auto hostile = makeFx (sr, { { mb::driveIndex, 1.0f }, { mb::typeIndex, 2.0f } });
    std::vector<float> hl (4096, 0.1f), hr (4096, -0.1f);
    for (size_t i = 100; i < 4000; i += 97)
    {
        hl[i] = nan;
        hr[i + 1] = inf;
        hl[i + 2] = -inf;
        hr[i + 3] = 1.0e30f;
        hl[i + 4] = -1.0e30f;
    }
    runBlocks (*hostile, hl, hr, 64);
    CHECK (allFinite (hl));
    CHECK (allFinite (hr));
    CHECK (peakOf (hl) <= 16.0f);
    CHECK (peakOf (hr) <= 16.0f);

    // Zero-length and null blocks are harmless.
    hostile->process (hl.data(), hr.data(), 0, nullptr, nullptr, 120.0);
    hostile->process (nullptr, nullptr, 64, nullptr, nullptr, 120.0);

    // A silent tail after a loud burst decays to exact zero with no denormal residue.
    auto tail = makeFx (sr, { { mb::driveIndex, 1.0f }, { mb::typeIndex, 3.0f } });
    const size_t total = 4 * 48000;
    auto tl = makeSine (sr, total, 220.0, 0.5f);
    for (size_t i = 24000; i < total; ++i)
        tl[i] = 0.0f;
    auto tr = tl;
    runBlocks (*tail, tl, tr, 480);
    bool subnormal = false;
    for (const float x : tl)
        subnormal = subnormal || std::fpclassify (x) == FP_SUBNORMAL;
    CHECK_FALSE (subnormal);
    INFO ("tail peak in the last second " << peakOf (tl, total - 48000));
    CHECK (peakOf (tl, total - 48000) < 1.0e-6f);
}

TEST_CASE ("Mr Boss T08 switching 4x oversampling while playing stays finite and click-free", "[dsp][mrBoss][boss][stress]")
{
    const double sr = 48000.0;
    auto fx = makeFx (sr, { { mb::driveIndex, 0.6f } });
    const size_t total = 48000;
    const auto src = makeSine (sr, total, 440.0, 0.3f);
    auto l = src;
    auto r = src;
    bool os = true;
    for (size_t pos = 0; pos + 256 <= total; pos += 256)
    {
        if (pos > 0 && pos % 8192 == 0)
        {
            os = ! os;
            fx->setParam (mb::oversample4xIndex, os ? 1.0f : 0.0f);
        }
        fx->process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);
    }
    REQUIRE (allFinite (l));
    const float steady = maxStep (src, 0, total);
    INFO ("max step " << maxStep (l, 4000, total) << " steady source step " << steady);
    CHECK (maxStep (l, 4000, total) < 2.0f * steady + 0.02f);
    CHECK (peakOf (l) < 2.0f);
}

// =================================================================================================
// Diagnostics and benchmark (hidden)
// =================================================================================================
TEST_CASE ("Mr Boss diagnostics: voicing signatures", "[.diag][boss-diag]")
{
    const double sr = 48000.0;
    const size_t settle = 12000, window = 48000;
    const auto in = makeSine (sr, settle + window, 1000.0, 0.3f);
    for (int t = 0; t < 6; ++t)
    {
        const auto out = process (sr, { { mb::typeIndex, static_cast<float> (t) }, { mb::driveIndex, 0.7f } }, in);
        std::cout << "[boss-diag] " << kTypeNames[static_cast<size_t> (t)] << " H2..H5 dBc:";
        for (int k = 2; k <= 5; ++k)
            std::cout << " " << std::fixed << std::setprecision(1) << harmonicDbc (out, sr, 1000.0, k, settle, window);
        std::cout << " | tilt low/presence/air:";
        const double mid = smallSignalDb (t, 0.8f, 1000.0);
        std::cout << " " << smallSignalDb (t, 0.8f, 100.0) - mid << " " << smallSignalDb (t, 0.8f, 3000.0) - mid << " " << smallSignalDb (t, 0.8f, 10000.0) - mid << std::endl;
    }
}

TEST_CASE ("Mr Boss T09 performance benchmark", "[.perf][boss-perf]")
{
    const double sr = 48000.0;
    const double seconds = 4.0;
    const size_t total = static_cast<size_t> (seconds * sr);
    auto src = makeSine (sr, total, 330.0, 0.3f);
    for (size_t i = 0; i < total; ++i)
        src[i] += 0.1f * static_cast<float> (std::sin (kTwoPi * 3700.0 * static_cast<double> (i) / sr));

    for (const int os : { 1, 0 })
        for (const int block : { 64, 256 })
            for (const int instances : { 1, 8, 16 })
            {
                std::vector<std::unique_ptr<Effect>> fxs;
                for (int k = 0; k < instances; ++k)
                {
                    fxs.push_back (makeFx (sr, { { mb::typeIndex, static_cast<float> (k % 6) }, { mb::driveIndex, 0.7f }, { mb::mixIndex, 0.8f },
                                                  { mb::oversample4xIndex, static_cast<float> (os) } }));
                    fxs.back()->prepare (sr, block);
                    fxs.back()->setParam (mb::oversample4xIndex, static_cast<float> (os));
                    fxs.back()->setParam (mb::typeIndex, static_cast<float> (k % 6));
                    fxs.back()->setParam (mb::driveIndex, 0.7f);
                    fxs.back()->setParam (mb::mixIndex, 0.8f);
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
                std::cout << "[boss-perf] os=" << (os == 1 ? "4x" : "1x") << " instances=" << instances << " block=" << block << " 48kHz  cpu="
                          << std::fixed << std::setprecision (2) << cpuPercent << "% of real time ("
                          << std::setprecision (3) << cpuPercent / instances << "% per instance)" << " sink=" << sink << std::endl;
                CHECK (std::isfinite (sink));
                if (instances == 16)
                    CHECK (cpuPercent < 100.0);
            }
}
