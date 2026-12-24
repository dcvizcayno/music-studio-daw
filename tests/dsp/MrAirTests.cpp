#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrAir.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using namespace ms::dsp::mrAir;
using Catch::Matchers::WithinAbs;

namespace
{
    constexpr double pi = std::numbers::pi;
    using Samples = std::vector<float>;

    struct Stereo { Samples l, r; };

    Stereo render (Stereo x, const Settings& s, double sr = 48000.0, int block = 512)
    {
        Engine e;
        e.prepare (sr);
        const auto n = static_cast<int> (x.l.size());
        for (int i = 0; i < n; i += block)
            e.process (x.l.data() + i, x.r.data() + i, std::min (block, n - i), s);
        return x;
    }

    Samples noise (int n, float gain, unsigned seed = 7)
    {
        std::mt19937 rng (seed);
        std::normal_distribution<float> d (0.0f, gain);
        Samples v (static_cast<size_t> (n));
        for (auto& s : v) s = d (rng);
        return v;
    }

    Samples sine (int n, double hz, double sr, double amp)
    {
        Samples v (static_cast<size_t> (n));
        for (size_t i = 0; i < v.size(); ++i)
            v[i] = static_cast<float> (amp * std::sin (2.0 * pi * hz * static_cast<double> (i) / sr));
        return v;
    }

    double magnitude (const Samples& v, size_t from, double cyclesPerSample)
    {
        std::complex<double> sum;
        for (size_t i = from; i < v.size(); ++i)
            sum += static_cast<double> (v[i]) * std::polar (1.0, -2.0 * pi * cyclesPerSample * static_cast<double> (i));
        return std::abs (sum);
    }

    double db (double g) { return 20.0 * std::log10 (std::max (g, 1.0e-15)); }

    constexpr Voice voices[] { Voice::fixedLift, Voice::holdBack, Voice::harmonics };
}

TEST_CASE ("Mr Air: both dials at zero change nothing", "[mrair]")
{
    const Stereo in { noise (20000, 0.2f), noise (20000, 0.2f, 9) };
    for (const auto v : voices)
        for (const float smooth : { 0.0f, 50.0f, 100.0f })
        {
            const auto out = render (in, { 0, 0, smooth, 0, v });
            CHECK (out.l == in.l);
            CHECK (out.r == in.r);
        }
}

TEST_CASE ("Mr Air: the lift never dips below the dry signal and reaches its stated maximum", "[mrair]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const float p : { 0.0f, 25.0f, 50.0f, 100.0f })
            for (const float a : { 0.0f, 25.0f, 50.0f, 100.0f })
            {
                Stereo x { Samples (8192), Samples (8192) };
                x.l[0] = x.r[0] = 1.0f;
                const auto y = render (x, { p, a, 50, 0, Voice::fixedLift }, sr);
                double low = 99.0, high = -99.0;
                for (double hz = 20.0; hz < 20000.0; hz *= 1.06)
                {
                    const auto g = db (magnitude (y.l, 0, hz / sr));
                    low = std::min (low, g);
                    high = std::max (high, g);
                }
                INFO ("sr " << sr << " presence " << p << " air " << a);
                CHECK (low > -0.05);
                CHECK (high < liftDb (p, presenceMaxDb) + liftDb (a, airMaxDb) + 0.05);
                if (a == 0.0f)
                    CHECK_THAT (high, WithinAbs (liftDb (p, presenceMaxDb), 0.1));
            }
}

TEST_CASE ("Mr Air: no latency", "[mrair]")
{
    CHECK (Engine::latencySamples() == 0);
    for (const auto v : voices)
    {
        Stereo x { Samples (4096), Samples (4096) };
        x.l[1000] = x.r[1000] = 0.5f;
        const auto y = render (x, { 60, 60, 50, 0, v });
        const auto peak = std::max_element (y.l.begin(), y.l.end(), [] (float a, float b) { return std::fabs (a) < std::fabs (b); });
        CHECK (peak - y.l.begin() == 1000);
        CHECK (std::all_of (y.l.begin(), y.l.begin() + 1000, [] (float s) { return s == 0.0f; }));
    }
}

TEST_CASE ("Mr Air: a quiet take and a loud take get the same lift", "[mrair]")
{
    const auto base = noise (48000, 0.1f);
    auto quiet = base;
    for (auto& s : quiet) s *= 0.03125f;    // exactly -30.1 dB
    for (const auto v : voices)
    {
        const Settings s { 70, 70, 80, 0, v };
        const auto a = render ({ base, base }, s), b = render ({ quiet, quiet }, s);
        double err = 0.0, ref = 0.0;
        for (size_t i = 4800; i < base.size(); ++i)
        {
            err += std::pow (static_cast<double> (a.l[i]) - 32.0 * static_cast<double> (b.l[i]), 2);
            ref += std::pow (static_cast<double> (a.l[i]), 2);
        }
        CHECK (10.0 * std::log10 (err / ref + 1.0e-20) < -60.0);
    }
}

TEST_CASE ("Mr Air: the stereo image stays put", "[mrair]")
{
    const auto l = noise (48000, 0.2f);
    const Samples silent (l.size());
    const auto sided = render ({ l, silent }, { 80, 80, 100, 0, Voice::harmonics });
    CHECK (sided.r == silent);

    auto r = l;
    for (auto& s : r) s *= 0.25f;
    const auto y = render ({ l, r }, { 80, 80, 100, 0, Voice::holdBack });
    for (size_t i = 0; i < l.size(); i += 97)
        CHECK_THAT (y.r[i], WithinAbs (y.l[i] * 0.25f, 1.0e-6));
}

TEST_CASE ("Mr Air: a mono track and the same audio in stereo sound the same", "[mrair]")
{
    const auto x = noise (24000, 0.2f);
    for (const auto v : voices)
    {
        const Settings s { 70, 70, 60, 0, v };
        auto mono = x;
        Engine e;
        e.prepare (48000.0);
        e.process (mono.data(), nullptr, static_cast<int> (mono.size()), s);
        const auto both = render ({ x, x }, s).l;
        float worst = 0.0f;
        for (size_t i = 0; i < x.size(); ++i)
            worst = std::max (worst, std::fabs (mono[i] - both[i]));
        CHECK (worst < 1.0e-4f);
    }
}

TEST_CASE ("Mr Air: a bright burst is held back, more so with Smooth up", "[mrair]")
{
    // A 200 Hz tone with a loud hiss burst in the middle, like an S after a vowel.
    auto x = sine (48000, 400.0, 48000.0, 0.2);
    const auto hiss = noise (4800, 0.12f);
    for (size_t i = 0; i < hiss.size(); ++i) x[24000 + i] += hiss[i];
    const auto gainOf = [&] (Voice v, float smooth)
    {
        const auto y = render ({ x, x }, { 0, 100, smooth, 0, v }).l;
        double out = 0.0, in = 0.0;
        for (size_t i = 25000; i < 28500; ++i)
        {
            // First difference: weights the hiss, not the tone.
            out += std::pow (static_cast<double> (y[i] - y[i - 1]), 2);
            in += std::pow (static_cast<double> (x[i] - x[i - 1]), 2);
        }
        return 10.0 * std::log10 (out / in);
    };
    const auto fixed = gainOf (Voice::fixedLift, 50), soft = gainOf (Voice::holdBack, 0),
               mid = gainOf (Voice::holdBack, 50), firm = gainOf (Voice::holdBack, 100);
    CHECK (soft < fixed - 0.5);
    CHECK (mid < soft - 1.0);
    CHECK (firm < mid - 1.0);
}

TEST_CASE ("Mr Air: harmonics are clean on single tones", "[mrair]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        double worst = -200.0, worstHz = 0.0;
        for (double target = 1000.0; target < 20000.0; target += 730.0)
        {
            constexpr int size = 16384;
            const auto bin = static_cast<int> (std::lround (target / sr * size)) | 1;
            const auto x = sine (size * 4, bin * sr / size, sr, 0.5);
            auto y = render ({ x, x }, { 0, 100, 0, 0, Voice::harmonics }, sr).l;
            y.erase (y.begin(), y.end() - size);
            const auto tone = magnitude (y, 0, static_cast<double> (bin) / size);
            // Only folded products of the 2nd and 3rd harmonic can alias; look at those bins.
            for (const int h : { 2, 3, 4, 5 })
            {
                const auto raw = h * bin;
                if (raw < size / 2)
                    continue;
                const auto folded = std::abs (raw - size * static_cast<int> (std::lround (static_cast<double> (raw) / size)));
                if (folded == 0 || folded == bin)
                    continue;
                const auto level = db (magnitude (y, 0, static_cast<double> (folded) / size) / tone);
                if (level > worst) { worst = level; worstHz = bin * sr / size; }
            }
        }
        WARN ("rate " << sr << ": worst alias " << worst << " dB at " << worstHz << " Hz");
        CHECK (worst < -80.0);
    }
}

TEST_CASE ("Mr Air: a sudden hit does not turn the harmonics into a burst", "[mrair]")
{
    // Decaying noise hits out of silence, like a dry snare.
    auto x = noise (48000, 0.25f);
    for (size_t i = 0; i < x.size(); ++i)
        x[i] *= static_cast<float> (std::exp (-static_cast<double> (i % 12000) / 900.0));
    const auto plain = render ({ x, x }, { 60, 60, 50, 0, Voice::holdBack }).l;
    const auto harm = render ({ x, x }, { 60, 60, 50, 0, Voice::harmonics }).l;
    float dryPeak = 0.0f, addedPeak = 0.0f;
    for (size_t i = 0; i < x.size(); ++i)
    {
        dryPeak = std::max (dryPeak, std::fabs (x[i]));
        addedPeak = std::max (addedPeak, std::fabs (harm[i] - plain[i]));
    }
    INFO ("added " << db (addedPeak) << " dB, dry " << db (dryPeak) << " dB");
    CHECK (addedPeak < 0.18f * dryPeak);   // at least 15 dB under the hit
}

TEST_CASE ("Mr Air: block size does not matter, silence stays silent and bad samples do not stick", "[mrair]")
{
    const Settings s { 60, 80, 50, -3, Voice::harmonics };
    const Stereo in { noise (12000, 0.2f), noise (12000, 0.2f, 3) };
    const auto one = render (in, s, 48000.0, 1), big = render (in, s, 48000.0, 4096);
    CHECK (one.l == big.l);
    CHECK (one.r == big.r);

    const Stereo quiet { Samples (4800), Samples (4800) };
    CHECK (render (quiet, s).l == quiet.l);

    auto bad = in;
    bad.l[500] = std::numeric_limits<float>::quiet_NaN();
    bad.r[501] = std::numeric_limits<float>::infinity();
    const auto y = render (bad, { 60, 80, std::numeric_limits<float>::quiet_NaN(), 0, Voice::harmonics });
    CHECK (std::all_of (y.l.begin(), y.l.end(), [] (float v) { return std::isfinite (v); }));
    CHECK (std::all_of (y.r.begin(), y.r.end(), [] (float v) { return std::isfinite (v); }));
}

TEST_CASE ("Mr Air: the drawn curve is the filter that runs", "[mrair]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
        for (const double hz : { 700.0, 3200.0, 9000.0, 16000.0 })
        {
            constexpr int size = 32768;
            Samples x (size, 0.0f);
            x[0] = 0.25f;
            const auto y = render ({ x, x }, { 55, 45, 50, 0, Voice::fixedLift }, sr).l;
            const auto heard = db (magnitude (y, 0, hz / sr) / 0.25);
            INFO (sr << " Hz, at " << hz);
            CHECK_THAT (Engine::responseDb (hz, sr, liftDb (55, presenceMaxDb), liftDb (45, airMaxDb)), WithinAbs (heard, 0.02));
        }
}

TEST_CASE ("Mr Air: Hear added is exactly the output minus the input", "[mrair]")
{
    const Settings s { 60, 80, 50, 0, Voice::holdBack };
    const auto x = noise (24000, 0.1f);
    const auto full = render ({ x, x }, s).l;
    auto l = x, r = x;
    Engine e;
    e.prepare (48000.0);
    e.setHearAdded (true);
    e.process (l.data(), r.data(), static_cast<int> (l.size()), s);
    float worst = 0.0f;
    for (size_t i = 0; i < l.size(); ++i)
        worst = std::max (worst, std::fabs (l[i] - (full[i] - x[i])));
    CHECK (worst < 1.0e-6f);
}

TEST_CASE ("Mr Air: registered with permanent ids, neutral defaults and no delay", "[mrair]")
{
    using namespace ms::dsp;
    CHECK (std::string (toString (EffectType::mrAir)) == "mrAir");
    CHECK (std::string (displayName (EffectType::mrAir)) == "Mr Air");
    for (const char* id : { "mrAir", "mr_air", "native:mr_air" })
        CHECK (effectTypeFromString (id) == EffectType::mrAir);
    CHECK_FALSE (supportsSidechain (EffectType::mrAir));
    const auto& list = paramSpecs (EffectType::mrAir);
    REQUIRE (list.size() == paramCount);
    CHECK (std::string (list[presenceIndex].id) == "presence");
    CHECK (std::string (list[airIndex].id) == "air");
    CHECK (std::string (list[smoothIndex].id) == "smooth");
    CHECK (std::string (list[trimIndex].id) == "trim");

    auto fx = createEffect (EffectType::mrAir);
    REQUIRE (fx != nullptr);
    fx->prepare (48000.0, 512);
    CHECK (fx->latencySamples() == 0);
    const auto x = noise (4096, 0.2f);
    auto l = x, r = x;
    fx->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
    CHECK (l == x);
}

TEST_CASE ("Mr Air: meters read after Trim, and clip stays lit until reset", "[mrair]")
{
    using namespace ms::dsp;
    auto fx = createEffect (EffectType::mrAir);
    fx->prepare (48000.0, 512);
    fx->setParam (trimIndex, -6.0f);
    const auto run = [&] (double amp, double hz = 1000.0)
    {
        auto l = sine (48000, hz, 48000.0, amp), r = l;
        for (int i = 0; i + 512 <= 48000; i += 512)
            fx->process (l.data() + i, r.data() + i, 512, nullptr, nullptr, 120.0);
        return readTelemetry (*fx);
    };
    auto t = run (0.5);
    CHECK_THAT (t.peakLeftDb, WithinAbs (-12.0, 0.1));
    CHECK_THAT (t.rmsDb, WithinAbs (-15.0, 0.15));
    CHECK (t.hasSignal);
    CHECK_FALSE (t.clipped);
    CHECK (run (2.5).clipped);
    CHECK (run (0.1).clipped);
    resetClip (*fx);
    CHECK_FALSE (readTelemetry (*fx).clipped);

    setHearAdded (*fx, true);
    CHECK (hearAdded (*fx));
    auto l = sine (12000, 1000.0, 48000.0, 0.5), r = l;
    fx->reset();
    fx->process (l.data(), r.data(), 12000, nullptr, nullptr, 120.0);
    CHECK (readTelemetry (*fx).rmsDb < -80.0f);   // both dials at zero add nothing
    run (0.5);
    CHECK_FALSE (hearAdded (*fx));                // nobody renewed it, so it ran out
    CHECK_THAT (run (0.5).rmsDb, WithinAbs (-15.0, 0.15));
    CHECK_FALSE (hearAdded (*createEffect (EffectType::mrAir)));
}

TEST_CASE ("Mr Air: 30 presets with their own ids, inside the useful range", "[mrair][presets]")
{
    using namespace ms::dsp;
    const auto& bank = builtInPresets (EffectType::mrAir);
    REQUIRE (bank.size() == 30);
    CHECK (bank.front().id == "mrAirI00");
    for (const auto& p : bank)
    {
        INFO (p.id);
        const auto v = valuesFor (EffectType::mrAir, p);
        REQUIRE (v.size() == paramCount);
        CHECK (v[presenceIndex] <= 60.0f);
        CHECK (v[airIndex] <= 60.0f);
        CHECK (v[trimIndex] <= 0.0f);
        CHECK_FALSE (p.description.empty());
    }
}
