#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrFabPi.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;
namespace fab = ms::dsp::mrFabPi;

namespace
{
    constexpr double kPi = std::numbers::pi;
    constexpr float kNullLinear = 3.2e-6f;   // -110 dBFS

    using FxPtr = std::unique_ptr<Effect>;
    using Cd = std::complex<double>;

    FxPtr makeFx (double sr = 48000.0, int mode = 1, int block = 512)
    {
        auto fx = createEffect (EffectType::mrFabPi);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, block);
        fx->setParam (fab::processingModeIndex, static_cast<float> (mode));
        return fx;
    }

    void setBandParam (Effect& fx, int band, int offset, float value) { fx.setParam (fab::bandParam (band, offset), value); }

    struct BandSetup
    {
        int enabled = 1;
        fab::Shape shape = fab::Shape::bell;
        float freq = 1000.0f, gain = 0.0f, q = 1.0f, slope = 12.0f;
        fab::Place place = fab::Place::stereo;
    };

    void setBand (Effect& fx, int band, const BandSetup& s)
    {
        setBandParam (fx, band, fab::bShape, static_cast<float> (static_cast<int> (s.shape)));
        setBandParam (fx, band, fab::bFreq, s.freq);
        setBandParam (fx, band, fab::bGain, s.gain);
        setBandParam (fx, band, fab::bQ, s.q);
        setBandParam (fx, band, fab::bSlope, s.slope);
        setBandParam (fx, band, fab::bPlace, static_cast<float> (static_cast<int> (s.place)));
        setBandParam (fx, band, fab::bEnabled, static_cast<float> (s.enabled));
    }

    BandSetup bell (float f, float g, float q = 1.0f) { return { 1, fab::Shape::bell, f, g, q, 12.0f, fab::Place::stereo }; }

    std::vector<float> sine (size_t n, double freq, double amp, double sr, double phase = 0.0)
    {
        std::vector<float> v (n);
        for (size_t i = 0; i < n; ++i)
            v[i] = static_cast<float> (amp * std::sin (2.0 * kPi * freq * static_cast<double> (i) / sr + phase));
        return v;
    }

    std::vector<float> noise (size_t n, std::uint32_t seed, double amp)
    {
        std::vector<float> v (n);
        std::uint32_t s = seed;
        for (auto& x : v)
        {
            s = s * 1664525u + 1013904223u;
            x = static_cast<float> (amp * (static_cast<double> (s >> 8) / 8388608.0 - 1.0));
        }
        return v;
    }

    std::vector<float> mix (const std::vector<float>& a, const std::vector<float>& b)
    {
        std::vector<float> v (std::min (a.size(), b.size()));
        for (size_t i = 0; i < v.size(); ++i)
            v[i] = a[i] + b[i];
        return v;
    }

    void run (Effect& fx, std::vector<float>& l, std::vector<float>& r, int block = 512,
              const std::vector<float>* scL = nullptr, const std::vector<float>* scR = nullptr)
    {
        const int n = static_cast<int> (l.size());
        for (int pos = 0; pos < n; pos += block)
        {
            const int len = std::min (block, n - pos);
            const auto p = static_cast<size_t> (pos);
            fx.process (l.data() + pos, r.data() + pos, len,
                        scL != nullptr ? scL->data() + p : nullptr, scR != nullptr ? scR->data() + p : nullptr, 120.0);
        }
    }

    /** Lets the effect latch its parameters (latency, mode) before measuring. */
    void prime (Effect& fx, int blocks = 2)
    {
        std::vector<float> a (512, 0.0f), b (512, 0.0f);
        for (int i = 0; i < blocks; ++i)
            fx.process (a.data(), b.data(), 512, nullptr, nullptr, 120.0);
    }

    Cd project (const std::vector<float>& x, double f, double sr, size_t begin, size_t count)
    {
        double re = 0.0, im = 0.0;
        for (size_t i = begin; i < begin + count && i < x.size(); ++i)
        {
            const double ph = 2.0 * kPi * f * static_cast<double> (i) / sr;
            re += static_cast<double> (x[i]) * std::cos (ph);
            im -= static_cast<double> (x[i]) * std::sin (ph);
        }
        return { re, im };
    }

    /** Number of samples that holds a whole number of cycles of f. */
    size_t cycleWindow (double f, double sr)
    {
        const double cycles = std::max (8.0, std::floor (0.25 * f));
        return static_cast<size_t> (std::llround (cycles * sr / f));
    }

    struct Tone
    {
        Cd gain { 1.0, 0.0 };
        double db = 0.0;
    };

    Tone toneThrough (Effect& fx, double f, double sr, double amp = 0.25, int block = 512)
    {
        fx.reset();
        prime (fx);
        const size_t window = cycleWindow (f, sr);
        const size_t settle = static_cast<size_t> (std::max (0, fx.latencySamples())) + static_cast<size_t> (0.35 * sr);
        auto in = sine (settle + window, f, amp, sr);
        auto l = in, r = in;
        run (fx, l, r, block);
        const auto xi = project (in, f, sr, settle, window);
        const auto xo = project (l, f, sr, settle, window);
        Tone t;
        t.gain = xo / xi;
        t.db = 20.0 * std::log10 (std::max (1.0e-12, std::abs (t.gain)));
        return t;
    }

    double rms (const std::vector<float>& v, size_t from, size_t to)
    {
        to = std::min (to, v.size());
        if (to <= from)
            return 0.0;
        double acc = 0.0;
        for (size_t i = from; i < to; ++i)
            acc += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return std::sqrt (acc / static_cast<double> (to - from));
    }

    double toDb (double linear) { return 20.0 * std::log10 (std::max (1.0e-12, linear)); }

    float peakOf (const std::vector<float>& v, size_t from = 0, size_t to = std::numeric_limits<size_t>::max())
    {
        float p = 0.0f;
        for (size_t i = from; i < std::min (to, v.size()); ++i)
            p = std::max (p, std::fabs (v[i]));
        return p;
    }

    bool allFinite (const std::vector<float>& v)
    {
        for (const float x : v)
            if (! std::isfinite (x))
                return false;
        return true;
    }

    /** Largest |a[i + shiftA] - b[i]| (a is the delayed one). */
    float maxDiff (const std::vector<float>& a, const std::vector<float>& b, size_t shiftA, size_t from, size_t to)
    {
        float m = 0.0f;
        for (size_t i = from; i < to && i + shiftA < a.size() && i < b.size(); ++i)
            m = std::max (m, std::fabs (a[i + shiftA] - b[i]));
        return m;
    }

    std::vector<float> impulseResponse (Effect& fx, size_t length, int block = 512)
    {
        fx.reset();
        prime (fx);
        std::vector<float> l (length, 0.0f), r (length, 0.0f);
        l[0] = r[0] = 1.0f;
        run (fx, l, r, block);
        return l;
    }

    size_t peakIndex (const std::vector<float>& v)
    {
        size_t best = 0;
        float bestAbs = 0.0f;
        for (size_t i = 0; i < v.size(); ++i)
            if (std::fabs (v[i]) > bestAbs)
            {
                bestAbs = std::fabs (v[i]);
                best = i;
            }
        return best;
    }

    /** Width in octaves where a bell's analytical response stays above `level` dB. */
    double widthAbove (const Effect& fx, double centre, double level, double sr)
    {
        int count = 0;
        for (int i = -4000; i <= 4000; ++i)
        {
            const double f = centre * std::pow (2.0, i / 1000.0);
            if (f < 10.0 || f > 0.45 * sr)
                continue;
            if (fab::evaluateMagnitudeDb (fx, f, sr) >= level)
                ++count;
        }
        return count / 1000.0;
    }

    double harmonicDb (const std::vector<float>& x, double f0, double sr, size_t begin, size_t count, int harmonic)
    {
        const double fund = std::abs (project (x, f0, sr, begin, count));
        const double h = std::abs (project (x, f0 * harmonic, sr, begin, count));
        return toDb (h / std::max (1.0e-12, fund));
    }

    double thdDb (const std::vector<float>& x, double f0, double sr, size_t begin, size_t count)
    {
        const double fund = std::abs (project (x, f0, sr, begin, count));
        double acc = 0.0;
        for (int h = 2; h <= 9; ++h)
        {
            const double v = std::abs (project (x, f0 * h, sr, begin, count));
            acc += v * v;
        }
        return toDb (std::sqrt (acc) / std::max (1.0e-12, fund));
    }

    std::string idOf (int band, const char* suffix)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "b%02d_%s", band + 1, suffix);
        return buf;
    }
}

// ---------------------------------------------------------------------------------------------
// T01: registration and the 454 parameter, non-renumbering schema
// ---------------------------------------------------------------------------------------------

TEST_CASE ("Mr Fab-pi registration: 45 effects, ids, aliases, side-chain support and description", "[dsp][mrFabPi][fabpi]")
{
    CHECK (allEffectTypes.size() == 46);
    CHECK (std::string (toString (EffectType::mrFabPi)) == "mrFabPi");
    CHECK (std::string (displayName (EffectType::mrFabPi)) == "Mr. Fab-pi");
    CHECK (supportsSidechain (EffectType::mrFabPi));
    CHECK (effectTypeFromString ("mrFabPi") == EffectType::mrFabPi);
    CHECK (effectTypeFromString ("mr_fab_pi") == EffectType::mrFabPi);
    CHECK (effectTypeFromString ("native:mr_fab_pi") == EffectType::mrFabPi);
    CHECK (std::find (allEffectTypes.begin(), allEffectTypes.end(), EffectType::mrFabPi) != allEffectTypes.end());

    const std::string text = describe (EffectType::mrFabPi);
    CHECK_FALSE (text.empty());
    CHECK (text.find ("comp") == std::string::npos);
    CHECK (text.find ("vintage") == std::string::npos);
    for (const unsigned char c : text)
        CHECK ((c >= 0x20 && c < 0x7F));

    const auto fx = createEffect (EffectType::mrFabPi);
    REQUIRE (fx != nullptr);
    CHECK (fx->type() == EffectType::mrFabPi);
    CHECK (fx->latencySamples() >= 0);
}

TEST_CASE ("Mr Fab-pi parameter layout: 22 global + 24 x 18 band parameters, defaults and ranges", "[dsp][mrFabPi][fabpi]")
{
    const auto& specs = paramSpecs (EffectType::mrFabPi);
    REQUIRE (specs.size() == 454);
    REQUIRE (static_cast<int> (specs.size()) <= maxParams);
    CHECK (&specs == &fab::specs());
    CHECK (fab::paramCount == 454);
    CHECK (fab::globalParamCount == 22);
    CHECK (fab::paramsPerBand == 18);
    CHECK (fab::bandCount == 24);

    std::set<std::string> ids;
    for (const auto& s : specs)
    {
        INFO (s.id);
        CHECK (ids.insert (s.id).second);
        CHECK (s.min <= s.defaultValue);
        CHECK (s.defaultValue <= s.max);
        CHECK (s.min < s.max);
        for (const char* c = s.id; *c != '\0'; ++c)
            CHECK (static_cast<unsigned char> (*c) < 0x7F);
        for (const char* c = s.name; *c != '\0'; ++c)
            CHECK (static_cast<unsigned char> (*c) < 0x7F);
    }

    // Global defaults and ranges.
    auto spec = [&] (int i) -> const ParamSpec& { return specs[static_cast<size_t> (i)]; };
    CHECK (std::string (spec (fab::processingModeIndex).id) == "processingMode");
    CHECK (spec (fab::processingModeIndex).defaultValue == 1.0f);   // Natural Phase
    CHECK (choiceName (spec (fab::processingModeIndex), 1.0f) == "Natural Phase");
    CHECK (choiceCount (spec (fab::processingModeIndex)) == 3);
    CHECK (spec (fab::linearResolutionIndex).defaultValue == 1.0f);
    CHECK (choiceName (spec (fab::linearResolutionIndex), 1.0f) == "Medium");
    CHECK (choiceCount (spec (fab::linearResolutionIndex)) == 5);
    CHECK (spec (fab::characterModeIndex).defaultValue == 0.0f);
    CHECK (choiceName (spec (fab::characterModeIndex), 0.0f) == "Clean");
    CHECK (spec (fab::outputGainDbIndex).min == -96.0f);
    CHECK (spec (fab::outputGainDbIndex).max == 36.0f);
    CHECK (spec (fab::outputGainDbIndex).defaultValue == 0.0f);
    CHECK (spec (fab::outputPanIndex).min == -1.0f);
    CHECK (spec (fab::outputPanIndex).max == 1.0f);
    CHECK (spec (fab::outputPanIndex).defaultValue == 0.0f);
    CHECK (choiceCount (spec (fab::outputPanModeIndex)) == 2);
    CHECK (spec (fab::gainScaleIndex).min == 0.0f);
    CHECK (spec (fab::gainScaleIndex).max == 2.0f);
    CHECK (spec (fab::gainScaleIndex).defaultValue == 1.0f);   // 100 %
    CHECK (spec (fab::autoGainIndex).defaultValue == 0.0f);
    CHECK (spec (fab::phaseInvertIndex).defaultValue == 0.0f);
    CHECK (spec (fab::activeIndex).defaultValue == 1.0f);
    CHECK (spec (fab::displayRangeIndex).defaultValue == 2.0f);   // +/-12 dB
    CHECK (choiceCount (spec (fab::displayRangeIndex)) == 4);
    CHECK (spec (fab::gainQInteractionIndex).defaultValue == 0.0f);
    CHECK (spec (fab::soloBandIndex).defaultValue == -1.0f);
    CHECK (spec (fab::soloLevelDbIndex).min == -24.0f);
    CHECK (spec (fab::soloLevelDbIndex).max == 12.0f);
    CHECK (spec (fab::analyzerTiltIndex).defaultValue == Approx (4.5f));
    CHECK (spec (fab::analyzerResIndex).defaultValue == 2.0f);
    CHECK (choiceCount (spec (fab::channelLayoutIndex)) == 5);
    CHECK (spec (fab::channelLayoutIndex).defaultValue == 0.0f);

    // Every band: ids b01_* .. b24_*, 18 parameters, all bands default Off.
    static const char* const suffix[fab::paramsPerBand] {
        "enabled", "shape", "freq", "gain", "q", "slope", "place", "dynRange", "dynThresh", "dynAttack", "dynRelease",
        "dynTrigger", "dynScLow", "dynScHigh", "dynExtSc", "spectral", "specDensity", "specTilt" };
    for (int b = 0; b < fab::bandCount; ++b)
    {
        INFO ("band " << b + 1);
        CHECK (fab::bandBase (b) == 22 + b * 18);
        for (int o = 0; o < fab::paramsPerBand; ++o)
        {
            const auto id = idOf (b, suffix[o]);
            CHECK (std::string (spec (fab::bandParam (b, o)).id) == id);
            CHECK (paramIndex (EffectType::mrFabPi, id) == fab::bandBase (b) + o);
        }
        CHECK (spec (fab::bandParam (b, fab::bEnabled)).defaultValue == 0.0f);   // Off
        CHECK (choiceCount (spec (fab::bandParam (b, fab::bEnabled))) == 3);
        CHECK (choiceCount (spec (fab::bandParam (b, fab::bShape))) == 10);
        CHECK (choiceCount (spec (fab::bandParam (b, fab::bPlace))) == 12);
        CHECK (spec (fab::bandParam (b, fab::bFreq)).min == 10.0f);
        CHECK (spec (fab::bandParam (b, fab::bFreq)).max == 30000.0f);
        CHECK (spec (fab::bandParam (b, fab::bFreq)).defaultValue == 1000.0f);
        CHECK (spec (fab::bandParam (b, fab::bGain)).min == -30.0f);
        CHECK (spec (fab::bandParam (b, fab::bGain)).max == 30.0f);
        CHECK (spec (fab::bandParam (b, fab::bQ)).min == Approx (0.025f));
        CHECK (spec (fab::bandParam (b, fab::bQ)).max == Approx (40.0f));
        CHECK (spec (fab::bandParam (b, fab::bSlope)).max == 97.0f);
        CHECK (spec (fab::bandParam (b, fab::bSlope)).defaultValue == 12.0f);
        CHECK (spec (fab::bandParam (b, fab::bDynThresh)).defaultValue == 1.0f);   // Auto
        CHECK (spec (fab::bandParam (b, fab::bDynAttack)).defaultValue == 0.5f);
        CHECK (spec (fab::bandParam (b, fab::bDynRelease)).defaultValue == 0.5f);
        CHECK (spec (fab::bandParam (b, fab::bSpecTilt)).defaultValue == 1.0f);
    }
    CHECK (std::string (spec (fab::bandParam (0, fab::bShape)).name).find ("Shape") != std::string::npos);

    // A fresh effect carries the spec defaults everywhere.
    const auto fx = createEffect (EffectType::mrFabPi);
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (fx->param (static_cast<int> (i)) == Approx (specs[i].defaultValue));
}

TEST_CASE ("Mr Fab-pi band ids never renumber: deleting band 1 leaves band 2 untouched", "[dsp][mrFabPi][fabpi]")
{
    auto fx = makeFx (48000.0, 0);
    setBand (*fx, 0, bell (400.0f, 3.0f));
    setBand (*fx, 1, bell (2500.0f, 7.0f, 2.0f));
    const int b2Freq = paramIndex (EffectType::mrFabPi, "b02_freq");
    const int b2Gain = paramIndex (EffectType::mrFabPi, "b02_gain");
    REQUIRE (b2Freq == fab::bandBase (1) + fab::bFreq);
    REQUIRE (b2Gain == fab::bandBase (1) + fab::bGain);

    const double before = fab::evaluateBandMagnitudeDb (*fx, 1, 2500.0, 48000.0);
    CHECK (before == Approx (7.0).margin (0.1));

    // "Delete" band 1: every one of its parameters goes back to its default (Off).
    const auto& specs = paramSpecs (EffectType::mrFabPi);
    for (int o = 0; o < fab::paramsPerBand; ++o)
        fx->setParam (fab::bandParam (0, o), specs[static_cast<size_t> (fab::bandParam (0, o))].defaultValue);

    CHECK (paramIndex (EffectType::mrFabPi, "b02_freq") == b2Freq);
    CHECK (fx->param (b2Freq) == Approx (2500.0f));
    CHECK (fx->param (b2Gain) == Approx (7.0f));
    CHECK (fx->param (fab::bandParam (1, fab::bEnabled)) == 1.0f);
    CHECK (fab::evaluateBandMagnitudeDb (*fx, 1, 2500.0, 48000.0) == Approx (before).margin (1.0e-9));
    CHECK (fab::evaluateBandMagnitudeDb (*fx, 0, 400.0, 48000.0) == Approx (0.0).margin (1.0e-9));
    CHECK (fab::evaluateMagnitudeDb (*fx, 2500.0, 48000.0) == Approx (before).margin (0.01));

    // Audio of band 2 alone is identical whether band 1 was ever used.
    auto fresh = makeFx (48000.0, 0);
    setBand (*fresh, 1, bell (2500.0f, 7.0f, 2.0f));
    const auto a = toneThrough (*fx, 2500.0, 48000.0);
    const auto b = toneThrough (*fresh, 2500.0, 48000.0);
    CHECK (a.db == Approx (b.db).margin (1.0e-4));
}

// ---------------------------------------------------------------------------------------------
// T02: ten shapes, fractional slopes, brickwall, Gain-Q
// ---------------------------------------------------------------------------------------------

namespace
{
    struct ShapeCase
    {
        const char* name;
        BandSetup band;
    };

    std::vector<ShapeCase> shapeCases()
    {
        auto mk = [] (fab::Shape s, float f, float g, float q, float slope)
        {
            BandSetup b;
            b.shape = s; b.freq = f; b.gain = g; b.q = q; b.slope = slope;
            return b;
        };
        return {
            { "Bell",       mk (fab::Shape::bell, 1000.0f, 6.0f, 1.5f, 12.0f) },
            { "Low Shelf",  mk (fab::Shape::lowShelf, 300.0f, 6.0f, 1.0f, 12.0f) },
            { "Low Cut",    mk (fab::Shape::lowCut, 200.0f, 0.0f, 1.0f, 24.0f) },
            { "High Shelf", mk (fab::Shape::highShelf, 3000.0f, -6.0f, 1.0f, 12.0f) },
            { "High Cut",   mk (fab::Shape::highCut, 5000.0f, 0.0f, 1.0f, 24.0f) },
            { "Notch",      mk (fab::Shape::notch, 2000.0f, 0.0f, 2.0f, 12.0f) },
            { "Band Pass",  mk (fab::Shape::bandPass, 1000.0f, 0.0f, 2.0f, 12.0f) },
            { "Tilt Shelf", mk (fab::Shape::tiltShelf, 1000.0f, 6.0f, 1.0f, 6.0f) },
            { "Flat Tilt",  mk (fab::Shape::flatTilt, 1000.0f, 6.0f, 1.0f, 12.0f) },
            { "All Pass",   mk (fab::Shape::allPass, 1000.0f, 0.0f, 1.0f, 12.0f) } };
    }
}

TEST_CASE ("Mr Fab-pi all ten shapes: analytical response matches measured sine sweeps", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    const double freqs[] { 40.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 12000.0 };

    for (const int mode : { 0, 1 })
    {
        for (const auto& c : shapeCases())
        {
            INFO ("shape " << c.name << ", mode " << mode);
            auto fx = makeFx (sr, mode);
            setBand (*fx, 0, c.band);
            const double tol = mode == 0 ? 0.08 : 0.5;
            for (const double f : freqs)
            {
                const double expected = fab::evaluateMagnitudeDb (*fx, f, sr);
                if (expected < -55.0)
                    continue;   // below the measurement floor
                const auto t = toneThrough (*fx, f, sr);
                INFO ("f = " << f << " expected " << expected << " measured " << t.db);
                CHECK (t.db == Approx (expected).margin (tol));
            }
        }
    }
}

TEST_CASE ("Mr Fab-pi shape curves: each shape does what its name says", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto eval = [] (const Effect& fx, double f) { return fab::evaluateMagnitudeDb (fx, f, sr); };
    for (const auto& c : shapeCases())
    {
        auto fx = makeFx (sr, 1);
        setBand (*fx, 0, c.band);
        INFO (c.name);
        const std::string n = c.name;
        if (n == "Bell")
        {
            CHECK (eval (*fx, 1000.0) == Approx (6.0).margin (0.05));
            CHECK (std::abs (eval (*fx, 60.0)) < 0.5);
            CHECK (std::abs (eval (*fx, 16000.0)) < 0.5);
            CHECK (eval (*fx, 1000.0) > eval (*fx, 1500.0));
            CHECK (eval (*fx, 1000.0) > eval (*fx, 700.0));
        }
        else if (n == "Low Shelf")
        {
            CHECK (eval (*fx, 20.0) > 5.0);
            CHECK (std::abs (eval (*fx, 8000.0)) < 0.3);
            CHECK (eval (*fx, 300.0) == Approx (3.0).margin (1.0));
        }
        else if (n == "High Shelf")
        {
            CHECK (eval (*fx, 18000.0) < -4.5);
            CHECK (std::abs (eval (*fx, 100.0)) < 0.3);
        }
        else if (n == "Low Cut")
        {
            CHECK (eval (*fx, 200.0) == Approx (-3.0).margin (0.5));
            CHECK (eval (*fx, 50.0) < -20.0);
            CHECK (std::abs (eval (*fx, 4000.0)) < 0.1);
        }
        else if (n == "High Cut")
        {
            CHECK (eval (*fx, 5000.0) == Approx (-3.0).margin (0.5));
            CHECK (eval (*fx, 20000.0) < -20.0);
            CHECK (std::abs (eval (*fx, 200.0)) < 0.1);
        }
        else if (n == "Notch")
        {
            CHECK (eval (*fx, 2000.0) < -30.0);
            CHECK (std::abs (eval (*fx, 200.0)) < 0.5);
            CHECK (std::abs (eval (*fx, 15000.0)) < 0.5);
        }
        else if (n == "Band Pass")
        {
            CHECK (eval (*fx, 1000.0) == Approx (0.0).margin (0.5));
            CHECK (eval (*fx, 100.0) < -15.0);
            CHECK (eval (*fx, 10000.0) < -15.0);
        }
        else if (n == "Tilt Shelf")
        {
            CHECK (eval (*fx, 30.0) == Approx (-3.0).margin (1.0));
            CHECK (eval (*fx, 16000.0) == Approx (3.0).margin (1.0));
            CHECK (std::abs (eval (*fx, 1000.0)) < 0.6);
        }
        else if (n == "Flat Tilt")
        {
            CHECK (std::abs (eval (*fx, 1000.0)) < 0.3);
            CHECK (eval (*fx, 250.0) < eval (*fx, 1000.0));
            CHECK (eval (*fx, 1000.0) < eval (*fx, 4000.0));
            CHECK (eval (*fx, 62.0) < eval (*fx, 250.0));
            CHECK (eval (*fx, 4000.0) < eval (*fx, 16000.0));
        }
        else if (n == "All Pass")
        {
            for (const double f : { 50.0, 300.0, 1000.0, 3000.0, 12000.0 })
                CHECK (std::abs (eval (*fx, f)) <= 0.25);
        }
    }
}

TEST_CASE ("Mr Fab-pi All Pass keeps the magnitude flat while it shifts the phase", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto fx = makeFx (sr, 0);   // zero latency: the phase is the filter's own
    BandSetup ap;
    ap.shape = fab::Shape::allPass; ap.freq = 1000.0f; ap.q = 1.0f; ap.slope = 12.0f;
    setBand (*fx, 0, ap);
    for (const double f : { 100.0, 400.0, 1000.0, 2500.0, 9000.0 })
    {
        const auto t = toneThrough (*fx, f, sr);
        INFO ("f = " << f);
        CHECK (std::abs (t.db) <= 0.25);
    }
    const auto atCentre = toneThrough (*fx, 1000.0, sr);
    CHECK (atCentre.gain.real() < -0.8);   // 180 degrees at the centre of a second order all pass
    const auto below = toneThrough (*fx, 100.0, sr);
    CHECK (std::abs (std::arg (below.gain)) > 0.2);   // already turning well below the centre
    // The reference (no band) has no phase shift at all.
    auto flat = makeFx (sr, 0);
    CHECK (std::abs (std::arg (toneThrough (*flat, 1000.0, sr).gain)) < 1.0e-3);
}

TEST_CASE ("Mr Fab-pi fractional slopes 0 to 96 dB/oct give monotonically steeper cuts", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    const float slopes[] { 3.5f, 6.0f, 12.0f, 18.0f, 24.0f, 36.0f, 48.0f, 72.0f, 96.0f };

    for (const auto shape : { fab::Shape::lowCut, fab::Shape::highCut })
    {
        auto fx = makeFx (sr, 1);
        double previous = 1.0;
        for (const float slope : slopes)
        {
            BandSetup b;
            b.shape = shape; b.freq = 1000.0f; b.q = 1.0f; b.slope = slope;
            setBand (*fx, 0, b);
            const double probe = shape == fab::Shape::lowCut ? 500.0 : 2000.0;   // one octave into the stop band
            const double db = fab::evaluateMagnitudeDb (*fx, probe, sr);
            INFO ("slope " << slope << " probe " << probe << " -> " << db << " dB");
            CHECK (db < previous - 0.5);   // strictly steeper each step
            previous = db;
            // Corner stays near -3 dB for every slope that has a real filter.
            if (slope >= 6.0f)
                CHECK (fab::evaluateMagnitudeDb (*fx, 1000.0, sr) == Approx (-3.0).margin (0.8));
        }
    }

    // Fractions sit between their neighbours: 3.5 dB/oct is milder than 6, 18 is between 12 and 24.
    auto fx = makeFx (sr, 1);
    auto cutAt = [&] (float slope)
    {
        BandSetup b;
        b.shape = fab::Shape::lowCut; b.freq = 1000.0f; b.slope = slope;
        setBand (*fx, 0, b);
        return fab::evaluateMagnitudeDb (*fx, 250.0, sr);
    };
    CHECK (cutAt (3.5f) > cutAt (6.0f));
    CHECK (cutAt (18.0f) < cutAt (12.0f));
    CHECK (cutAt (18.0f) > cutAt (24.0f));
    CHECK (cutAt (30.0f) < cutAt (24.0f));
    CHECK (cutAt (30.0f) > cutAt (36.0f));

    // Measured on audio: one octave below a 1 kHz low cut at 18, 36 and 72 dB/oct.
    auto m = makeFx (sr, 1);
    double last = 1.0;
    for (const float slope : { 18.0f, 36.0f, 72.0f })
    {
        BandSetup b;
        b.shape = fab::Shape::lowCut; b.freq = 1000.0f; b.slope = slope;
        setBand (*m, 0, b);
        const auto t = toneThrough (*m, 500.0, sr, 0.5);
        INFO ("measured slope " << slope << " -> " << t.db);
        CHECK (t.db < last - 8.0);
        CHECK (t.db < -(static_cast<double> (slope) - 4.0));
        last = t.db;
    }
}

TEST_CASE ("Mr Fab-pi Brickwall low-pass and high-pass drop at least 48 dB within half an octave", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1 })
    {
        INFO ("mode " << mode);
        // Low-pass at 10 kHz, Brickwall slope.
        auto lp = makeFx (sr, mode);
        BandSetup b;
        b.shape = fab::Shape::highCut; b.freq = 10000.0f; b.slope = 97.0f;
        setBand (*lp, 0, b);
        CHECK (std::abs (fab::evaluateMagnitudeDb (*lp, 4000.0, sr)) < 1.0);
        CHECK (fab::evaluateMagnitudeDb (*lp, 10000.0 * std::pow (2.0, 0.5), sr) < -48.0);
        const auto passLp = toneThrough (*lp, 5000.0, sr);
        CHECK (std::abs (passLp.db) < 1.0);
        const auto stopLp = toneThrough (*lp, 10000.0 * std::pow (2.0, 0.5) * 1.02, sr, 0.5);
        CHECK (stopLp.db < -48.0);

        // High-pass at 1 kHz, Brickwall slope.
        auto hp = makeFx (sr, mode);
        b.shape = fab::Shape::lowCut; b.freq = 1000.0f; b.slope = 97.0f;
        setBand (*hp, 0, b);
        CHECK (std::abs (fab::evaluateMagnitudeDb (*hp, 3000.0, sr)) < 1.0);
        CHECK (fab::evaluateMagnitudeDb (*hp, 1000.0 / std::pow (2.0, 0.5), sr) < -48.0);
        const auto passHp = toneThrough (*hp, 3000.0, sr);
        CHECK (std::abs (passHp.db) < 1.0);
        const auto stopHp = toneThrough (*hp, 1000.0 / std::pow (2.0, 0.5) * 0.98, sr, 0.5);
        CHECK (stopHp.db < -48.0);
    }

    // The boundary between a very steep slope and the brickwall: 96 dB/oct is a real slope, > 96.5 is the brickwall.
    auto fx = makeFx (sr, 1);
    BandSetup s;
    s.shape = fab::Shape::lowCut; s.freq = 1000.0f; s.slope = 96.0f;
    setBand (*fx, 0, s);
    const double steep = fab::evaluateMagnitudeDb (*fx, 707.0, sr);
    s.slope = 97.0f;
    setBand (*fx, 0, s);
    const double wall = fab::evaluateMagnitudeDb (*fx, 707.0, sr);
    CHECK (steep < -48.0);
    CHECK (wall < -48.0);
    CHECK (fab::effectiveSlope (fab::Shape::lowCut, 97.0f) >= fab::brickwallSlope);
    CHECK (fab::effectiveSlope (fab::Shape::bell, 3.0f) == 12.0f);      // shape minimums
    CHECK (fab::effectiveSlope (fab::Shape::notch, 0.0f) == 12.0f);
    CHECK (fab::effectiveSlope (fab::Shape::lowShelf, 1.0f) == 6.0f);
    CHECK (fab::effectiveSlope (fab::Shape::tiltShelf, 0.0f) == 6.0f);
    CHECK (fab::effectiveSlope (fab::Shape::highCut, 0.0f) == 0.0f);
}

TEST_CASE ("Mr Fab-pi Gain-Q interaction narrows a bell as its gain grows", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto plain = makeFx (sr, 1);
    auto coupled = makeFx (sr, 1);
    coupled->setParam (fab::gainQInteractionIndex, 1.0f);
    for (auto* fx : { plain.get(), coupled.get() })
        setBand (*fx, 0, bell (1000.0f, 12.0f, 1.0f));

    const double plainWidth = widthAbove (*plain, 1000.0, 6.0, sr);
    const double coupledWidth = widthAbove (*coupled, 1000.0, 6.0, sr);
    INFO ("plain " << plainWidth << " oct, coupled " << coupledWidth << " oct");
    CHECK (plainWidth > 0.5);
    CHECK (coupledWidth < plainWidth * 0.95);
    CHECK (fab::evaluateMagnitudeDb (*coupled, 1000.0, sr) == Approx (12.0).margin (0.05));   // the peak is unchanged

    // At low gain the interaction hardly matters; at high gain it narrows more.
    auto lowGain = makeFx (sr, 1);
    lowGain->setParam (fab::gainQInteractionIndex, 1.0f);
    setBand (*lowGain, 0, bell (1000.0f, 3.0f, 1.0f));
    auto lowPlain = makeFx (sr, 1);
    setBand (*lowPlain, 0, bell (1000.0f, 3.0f, 1.0f));
    const double lowRatio = widthAbove (*lowGain, 1000.0, 1.5, sr) / widthAbove (*lowPlain, 1000.0, 1.5, sr);
    const double highRatio = coupledWidth / plainWidth;
    CHECK (highRatio < lowRatio);

    // Off is the default and a cut narrows too (magnitude of gain).
    CHECK (makeFx (sr, 1)->param (fab::gainQInteractionIndex) == 0.0f);
    auto cutCoupled = makeFx (sr, 1);
    cutCoupled->setParam (fab::gainQInteractionIndex, 1.0f);
    setBand (*cutCoupled, 0, bell (1000.0f, -12.0f, 1.0f));
    auto cutPlain = makeFx (sr, 1);
    setBand (*cutPlain, 0, bell (1000.0f, -12.0f, 1.0f));
    auto widthBelow = [&] (const Effect& fx)
    {
        int count = 0;
        for (int i = -4000; i <= 4000; ++i)
            if (fab::evaluateMagnitudeDb (fx, 1000.0 * std::pow (2.0, i / 1000.0), sr) <= -6.0)
                ++count;
        return count / 1000.0;
    };
    CHECK (widthBelow (*cutCoupled) < widthBelow (*cutPlain) * 0.95);
}

// ---------------------------------------------------------------------------------------------
// T03: processing modes and exact plug-in delay compensation
// ---------------------------------------------------------------------------------------------

TEST_CASE ("Mr Fab-pi Zero Latency reports 0 samples and stays analog-matched near Nyquist", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 44100.0;
    auto fx = makeFx (sr, 0);
    CHECK (fx->latencySamples() == 0);
    setBand (*fx, 0, bell (15000.0f, 6.0f, 2.0f));
    prime (*fx);
    CHECK (fx->latencySamples() == 0);

    CHECK (fab::evaluateMagnitudeDb (*fx, 15000.0, sr) == Approx (6.0).margin (0.25));
    // An analog bell of this width still lifts the band edge toward Nyquist; a cramped digital one would fall to 0 dB.
    CHECK (fab::evaluateMagnitudeDb (*fx, 19000.0, sr) > 1.0);
    CHECK (fab::evaluateMagnitudeDb (*fx, 12000.0, sr) > 1.0);

    const auto atCentre = toneThrough (*fx, 15000.0, sr);
    CHECK (atCentre.db == Approx (6.0).margin (0.4));
    const auto nearNyquist = toneThrough (*fx, 19000.0, sr);
    CHECK (nearNyquist.db > 1.0);
    CHECK (nearNyquist.db == Approx (fab::evaluateMagnitudeDb (*fx, 19000.0, sr)).margin (0.1));

    // Zero latency is exactly the dry sample position when nothing is active.
    auto flat = makeFx (sr, 0);
    auto in = noise (4096, 7u, 0.3);
    auto l = in, r = in;
    run (*flat, l, r);
    CHECK (maxDiff (l, in, 0, 0, in.size()) == 0.0f);
}

TEST_CASE ("Mr Fab-pi Natural Phase reports the 16 sample oversampler delay and keeps high frequencies accurate", "[dsp][mrFabPi][fabpi]")
{
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("sr " << sr);
        auto fx = makeFx (sr, 1);
        CHECK (fab::naturalPhaseLatencySamples == 16);
        CHECK (fx->latencySamples() == 16);
        setBand (*fx, 0, bell (static_cast<float> (std::min (15000.0, 0.34 * sr)), 6.0f, 2.0f));
        prime (*fx);
        CHECK (fx->latencySamples() == 16);
        const double f = std::min (15000.0, 0.34 * sr);
        const auto t = toneThrough (*fx, f, sr);
        CHECK (t.db == Approx (6.0).margin (0.6));   // the 4x oversampler kernel droops about 0.4 dB at 15 kHz
        CHECK (t.db == Approx (fab::evaluateMagnitudeDb (*fx, f, sr)).margin (0.6));
    }

    // Flat: the output is the input delayed by exactly 16 samples.
    constexpr double sr = 48000.0;
    auto flat = makeFx (sr, 1);
    auto in = noise (8192, 3u, 0.4);
    auto l = in, r = in;
    run (*flat, l, r, 300);
    CHECK (maxDiff (l, in, 16, 0, in.size() - 16) < kNullLinear);

    // With an active broad bell the impulse still peaks at (or just after) the reported delay.
    auto fx = makeFx (sr, 1);
    setBand (*fx, 0, bell (1000.0f, 6.0f, 1.0f));
    const auto ir = impulseResponse (*fx, 2048);
    const auto peak = peakIndex (ir);
    INFO ("peak at " << peak);
    CHECK (peak >= 16);
    CHECK (peak <= 18);

    // Natural phase keeps the phase of the analog curve: a boost at 1 kHz has (almost) no pre-ringing before the delay.
    CHECK (peakOf (ir, 0, 12) < 0.03f * peakOf (ir));
}

TEST_CASE ("Mr Fab-pi Linear Phase latency per resolution and sample rate", "[dsp][mrFabPi][fabpi]")
{
    CHECK (fab::linearPhaseLatencyAt441 (0) == 3072);
    CHECK (fab::linearPhaseLatencyAt441 (1) == 5120);
    CHECK (fab::linearPhaseLatencyAt441 (2) == 9216);
    CHECK (fab::linearPhaseLatencyAt441 (3) == 17408);
    CHECK (fab::linearPhaseLatencyAt441 (4) == 66560);

    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        for (int res = 0; res < 5; ++res)
        {
            INFO ("sr " << sr << " resolution " << res);
            const int expected = static_cast<int> (std::llround (static_cast<double> (fab::linearPhaseLatencyAt441 (res)) * sr / 44100.0));
            CHECK (fab::linearPhaseLatency (res, sr) >= fab::linearPhaseLatencyAt441 (res));
            CHECK (std::abs (fab::linearPhaseLatency (res, sr) - expected) <= 1);

            auto fx = makeFx (sr, 2);
            fx->setParam (fab::linearResolutionIndex, static_cast<float> (res));
            setBand (*fx, 0, bell (1000.0f, 6.0f));
            prime (*fx);
            CHECK (fx->latencySamples() == fab::linearPhaseLatency (res, sr));
            if (sr == 44100.0)
                CHECK (fx->latencySamples() == fab::linearPhaseLatencyAt441 (res));
        }
    }
}

TEST_CASE ("Mr Fab-pi Linear Phase impulse peaks at the reported latency and is symmetric", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 44100.0;
    for (const int res : { 0, 1, 2 })
    {
        INFO ("resolution " << res);
        auto fx = makeFx (sr, 2);
        fx->setParam (fab::linearResolutionIndex, static_cast<float> (res));
        BandSetup b;
        b.shape = fab::Shape::bell; b.freq = 1000.0f; b.gain = 6.0f; b.q = 1.0f;
        setBand (*fx, 0, b);
        BandSetup shelf;
        shelf.shape = fab::Shape::highShelf; shelf.freq = 6000.0f; shelf.gain = -4.0f;
        setBand (*fx, 1, shelf);
        prime (*fx);
        const int lat = fx->latencySamples();
        REQUIRE (lat == fab::linearPhaseLatencyAt441 (res));

        const auto ir = impulseResponse (*fx, static_cast<size_t> (lat) + 4096, 256);
        REQUIRE (allFinite (ir));
        CHECK (peakIndex (ir) == static_cast<size_t> (lat));
        const float peak = std::fabs (ir[static_cast<size_t> (lat)]);
        CHECK (peak > 0.5f);
        float worst = 0.0f;
        for (size_t k = 1; k <= 1500; ++k)
            worst = std::max (worst, std::fabs (ir[static_cast<size_t> (lat) + k] - ir[static_cast<size_t> (lat) - k]));
        INFO ("asymmetry " << worst);
        CHECK (worst < 2.0e-4f * peak + 1.0e-6f);
    }

    // Very High and Maximum still land on their exact delay.
    for (const int res : { 3, 4 })
    {
        INFO ("resolution " << res);
        auto fx = makeFx (sr, 2);
        fx->setParam (fab::linearResolutionIndex, static_cast<float> (res));
        setBand (*fx, 0, bell (1000.0f, 6.0f));
        prime (*fx);
        const int lat = fx->latencySamples();
        REQUIRE (lat == fab::linearPhaseLatencyAt441 (res));
        const auto ir = impulseResponse (*fx, static_cast<size_t> (lat) + 2048, 1024);
        REQUIRE (allFinite (ir));
        CHECK (peakIndex (ir) == static_cast<size_t> (lat));
    }
}

TEST_CASE ("Mr Fab-pi every mode lines up with the dry signal when nothing is active", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1, 2 })
    {
        for (const int res : { 0, 1 })
        {
            if (mode != 2 && res != 0)
                continue;
            INFO ("mode " << mode << " resolution " << res);
            auto fx = makeFx (sr, mode);
            fx->setParam (fab::linearResolutionIndex, static_cast<float> (res));
            prime (*fx);
            const int lat = fx->latencySamples();
            auto in = noise (24000, 11u + static_cast<std::uint32_t> (mode), 0.4);
            auto l = in, r = in;
            run (*fx, l, r, 400);
            CHECK (maxDiff (l, in, static_cast<size_t> (lat), 0, in.size() - static_cast<size_t> (lat)) < kNullLinear);
            CHECK (maxDiff (r, in, static_cast<size_t> (lat), 0, in.size() - static_cast<size_t> (lat)) < kNullLinear);
        }
    }
}

TEST_CASE ("Mr Fab-pi parameter changes are zipper free in every mode", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1, 2 })
    {
        INFO ("mode " << mode);
        auto fx = makeFx (sr, mode);
        setBand (*fx, 0, bell (1000.0f, 0.0f, 1.0f));
        prime (*fx);
        const int lat = fx->latencySamples();
        const size_t n = 48000 + static_cast<size_t> (lat);
        auto l = sine (n, 1000.0, 0.25, sr), r = l;
        const size_t blocks = 256;
        for (size_t pos = 0; pos < n; pos += blocks)
        {
            if (pos == 24064)
                setBandParam (*fx, 0, fab::bGain, 6.0f);
            if (pos == 36096)
            {
                setBandParam (*fx, 0, fab::bFreq, 1400.0f);
                setBandParam (*fx, 0, fab::bGain, -4.0f);
            }
            const int len = static_cast<int> (std::min (blocks, n - pos));
            fx->process (l.data() + pos, r.data() + pos, len, nullptr, nullptr, 120.0);
        }
        REQUIRE (allFinite (l));
        // A 1 kHz tone of amplitude <= 0.5 has a second difference <= 0.5 * (2 pi f / sr)^2 = 0.0086.
        double worst = 0.0;
        for (size_t i = static_cast<size_t> (lat) + 8000; i + 1 < n; ++i)
            worst = std::max (worst, std::abs (static_cast<double> (l[i + 1]) - 2.0 * l[i] + l[i - 1]));
        INFO ("worst second difference " << worst);
        CHECK (worst < 0.02);
    }
}

TEST_CASE ("Mr Fab-pi dynamic and spectral bands rest at Very High and Maximum linear resolutions", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 44100.0;
    auto tones = [&] (size_t n)
    {
        auto a = sine (n, 3000.0, 0.3, sr);
        return mix (a, sine (n, 200.0, 0.2, sr));
    };
    for (const int res : { 0, 1, 2, 3, 4 })
    {
        for (const bool spectral : { false, true })
        {
            INFO ("resolution " << res << (spectral ? " spectral" : " dynamic"));
            auto fx = makeFx (sr, 2);
            fx->setParam (fab::linearResolutionIndex, static_cast<float> (res));
            setBand (*fx, 0, bell (3000.0f, 0.0f, 2.0f));
            setBandParam (*fx, 0, fab::bDynRange, -12.0f);
            setBandParam (*fx, 0, fab::bDynThresh, -40.0f);
            if (spectral)
                setBandParam (*fx, 0, fab::bSpectral, 1.0f);
            auto l = tones (20000), r = l;
            run (*fx, l, r, 1024);
            REQUIRE (allFinite (l));
            const auto tel = fab::readTelemetry (*fx);
            CHECK (tel.dynDisabledByResolution == (res >= 3));
            CHECK (tel.latencySamples == fx->latencySamples());
            if (res >= 3)
            {
                CHECK (fx->latencySamples() == fab::linearPhaseLatencyAt441 (res));   // no spectral delay added
                CHECK (std::abs (tel.bandDynGainDb[0]) < 0.01f);
            }
        }
    }

    // The other modes never disable dynamics.
    for (const int mode : { 0, 1 })
    {
        auto fx = makeFx (sr, mode);
        setBand (*fx, 0, bell (3000.0f, 0.0f, 2.0f));
        setBandParam (*fx, 0, fab::bDynRange, -12.0f);
        auto l = tones (8192), r = l;
        run (*fx, l, r, 1024);
        CHECK_FALSE (fab::readTelemetry (*fx).dynDisabledByResolution);
    }
}

TEST_CASE ("Mr Fab-pi spectral bands add the STFT delay in zero latency and natural phase", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1, 2 })
    {
        INFO ("mode " << mode);
        auto fx = makeFx (sr, mode);
        setBand (*fx, 0, bell (3200.0f, 0.0f, 3.0f));
        prime (*fx);
        const int base = fx->latencySamples();
        setBandParam (*fx, 0, fab::bDynRange, -12.0f);
        setBandParam (*fx, 0, fab::bSpectral, 1.0f);
        prime (*fx);
        CHECK (fx->latencySamples() == base + fab::spectralLatencySamples);
        // Off again: back to the plain latency.
        setBandParam (*fx, 0, fab::bSpectral, 0.0f);
        prime (*fx);
        CHECK (fx->latencySamples() == base);
        // A bypassed or Off band does not add the delay.
        setBandParam (*fx, 0, fab::bSpectral, 1.0f);
        setBandParam (*fx, 0, fab::bEnabled, 2.0f);
        prime (*fx);
        CHECK (fx->latencySamples() == base);
        setBandParam (*fx, 0, fab::bEnabled, 0.0f);
        prime (*fx);
        CHECK (fx->latencySamples() == base);
    }
}

// ---------------------------------------------------------------------------------------------
// T04: dynamic EQ and spectral dynamics (internal and external side-chain)
// ---------------------------------------------------------------------------------------------

namespace
{
    FxPtr dynamicBell (double sr, float range = -12.0f, float thresh = -30.0f, float freq = 3000.0f, int mode = 0)
    {
        auto fx = makeFx (sr, mode);
        setBand (*fx, 0, bell (freq, 0.0f, 2.0f));
        setBandParam (*fx, 0, fab::bDynRange, range);
        setBandParam (*fx, 0, fab::bDynThresh, thresh);
        return fx;
    }

    /** dB gain of a two-tone mix at `probe` (the other tone is just a companion). */
    double mixedToneDb (Effect& fx, double probe, double probeAmp, double other, double otherAmp, double sr,
                        const std::vector<float>* scL = nullptr, const std::vector<float>* scR = nullptr)
    {
        fx.reset();
        prime (fx);
        const size_t window = other > 0.0 ? std::max (cycleWindow (probe, sr), cycleWindow (other, sr)) : cycleWindow (probe, sr);
        const size_t settle = static_cast<size_t> (std::max (0, fx.latencySamples())) + static_cast<size_t> (0.6 * sr);
        const size_t total = settle + window;
        auto in = sine (total, probe, probeAmp, sr);
        if (other > 0.0)
            in = mix (in, sine (total, other, otherAmp, sr));
        auto l = in, r = in;
        run (fx, l, r, 512, scL, scR);
        const auto xi = project (in, probe, sr, settle, window);
        const auto xo = project (l, probe, sr, settle, window);
        return toDb (std::abs (xo / xi));
    }
}

TEST_CASE ("Mr Fab-pi Dynamic EQ cuts a loud band far more than a quiet one", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1 })
    {
        INFO ("mode " << mode);
        auto fx = dynamicBell (sr, -12.0f, -30.0f, 3000.0f, mode);
        const auto loud = toneThrough (*fx, 3000.0, sr, 0.5);        // -6 dBFS
        const auto quiet = toneThrough (*fx, 3000.0, sr, 0.004);     // -48 dBFS
        INFO ("loud " << loud.db << " dB, quiet " << quiet.db << " dB");
        CHECK (loud.db < -4.0);
        CHECK (loud.db >= -12.6);                  // never past the dynamic range
        CHECK (quiet.db > -0.6);
        CHECK (loud.db < quiet.db - 4.0);
        CHECK (fx->gainReductionDb() <= 0.0f);

        // The telemetry reports where the band moves.
        const auto in = sine (48000, 3000.0, 0.5, sr);
        auto l = in, r = in;
        run (*fx, l, r);
        const auto tel = fab::readTelemetry (*fx);
        CHECK (tel.bandDynGainDb[0] < -3.0f);
        CHECK (tel.bandDynGainDb[1] == 0.0f);
    }

    // A positive range lifts the band when it is loud.
    auto lift = dynamicBell (sr, 9.0f, -30.0f);
    CHECK (toneThrough (*lift, 3000.0, sr, 0.5).db > 3.0);
    CHECK (toneThrough (*lift, 3000.0, sr, 0.004).db < 0.6);

    // A loud tone far outside the band's detector does not trigger it.
    auto far = dynamicBell (sr, -12.0f, -30.0f);
    CHECK (std::abs (toneThrough (*far, 150.0, sr, 0.5).db) < 0.6);

    // Manual threshold: a threshold above the level never moves the band; below it does.
    auto high = dynamicBell (sr, -12.0f, 0.0f);
    CHECK (toneThrough (*high, 3000.0, sr, 0.25).db > -0.6);
    auto low = dynamicBell (sr, -12.0f, -50.0f);
    CHECK (toneThrough (*low, 3000.0, sr, 0.25).db < -4.0);

    // Auto threshold (the default): finite, bounded by the range, and not louder than the static band.
    auto autoThr = dynamicBell (sr, -12.0f, 1.0f);
    const auto a = toneThrough (*autoThr, 3000.0, sr, 0.5);
    CHECK (std::isfinite (a.db));
    CHECK (a.db <= 0.6);
    CHECK (a.db >= -12.6);
}

TEST_CASE ("Mr Fab-pi Dynamic EQ works on shelves and Flat Tilt", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto chord = [&] (double amp, size_t n)
    {
        auto v = sine (n, 120.0, amp, sr);
        v = mix (v, sine (n, 800.0, amp, sr));
        v = mix (v, sine (n, 3000.0, amp, sr));
        return mix (v, sine (n, 9000.0, amp, sr));
    };
    const fab::Shape shapes[] { fab::Shape::bell, fab::Shape::lowShelf, fab::Shape::highShelf, fab::Shape::tiltShelf, fab::Shape::flatTilt };
    for (const auto shape : shapes)
    {
        INFO ("shape " << static_cast<int> (shape));
        auto make = [&] ()
        {
            auto fx = makeFx (sr, 0);
            BandSetup b;
            b.shape = shape; b.freq = 1500.0f; b.gain = 0.0f; b.q = 1.0f; b.slope = 12.0f;
            setBand (*fx, 0, b);
            setBandParam (*fx, 0, fab::bDynRange, -12.0f);
            setBandParam (*fx, 0, fab::bDynThresh, -40.0f);
            return fx;
        };
        auto loud = make();
        auto l = chord (0.15, 48000), r = l;
        run (*loud, l, r);
        CHECK (fab::readTelemetry (*loud).bandDynGainDb[0] < -1.0f);

        auto quiet = make();
        l = chord (0.0015, 48000);
        r = l;
        run (*quiet, l, r);
        CHECK (fab::readTelemetry (*quiet).bandDynGainDb[0] > -0.5f);
    }
}

TEST_CASE ("Mr Fab-pi Free trigger listens to out-of-band energy inside its detector range", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto make = [&] (int trigger)
    {
        auto fx = dynamicBell (sr, -12.0f, -35.0f, 3000.0f);
        setBandParam (*fx, 0, fab::bDynTrigger, static_cast<float> (trigger));
        setBandParam (*fx, 0, fab::bDynScLow, 100.0f);
        setBandParam (*fx, 0, fab::bDynScHigh, 220.0f);
        return fx;
    };
    // 3 kHz at -44 dBFS (under the threshold on its own) plus a loud 150 Hz tone (-8 dBFS).
    auto band = make (0);
    auto freeFx = make (1);
    const double withBand = mixedToneDb (*band, 3000.0, 0.006, 150.0, 0.4, sr);
    const double withFree = mixedToneDb (*freeFx, 3000.0, 0.006, 150.0, 0.4, sr);
    INFO ("band trigger " << withBand << " dB, free trigger " << withFree << " dB");
    CHECK (withBand > -1.0);
    CHECK (withFree < -3.0);
    CHECK (withFree >= -12.6);

    // Without the 150 Hz energy even Free leaves the 3 kHz tone alone.
    auto quiet = make (1);
    CHECK (mixedToneDb (*quiet, 3000.0, 0.006, 0.0, 0.0, sr) > -1.0);
    // Energy outside the detector range does not trigger a Free band.
    auto outside = make (1);
    CHECK (mixedToneDb (*outside, 3000.0, 0.006, 8000.0, 0.4, sr) > -1.0);
}

TEST_CASE ("Mr Fab-pi Dynamic EQ follows the external side-chain and rests when it is silent", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    const size_t total = 60000;
    auto make = [&] (bool ext)
    {
        auto fx = dynamicBell (sr, -12.0f, -12.0f);
        setBandParam (*fx, 0, fab::bDynExtSc, ext ? 1.0f : 0.0f);
        return fx;
    };
    auto main = sine (total, 3000.0, 0.1, sr);       // -20 dBFS: quiet, under the threshold by itself
    const auto key = sine (total, 3000.0, 0.5, sr);  // -6 dBFS
    const std::vector<float> silent (total, 0.0f);
    const size_t window = cycleWindow (3000.0, sr);
    const size_t from = total - window;

    auto gainWith = [&] (Effect& fx, const std::vector<float>* sc)
    {
        fx.reset();
        auto l = main, r = main;
        run (fx, l, r, 512, sc, sc);
        return toDb (std::abs (project (l, 3000.0, sr, from, window) / project (main, 3000.0, sr, from, window)));
    };

    auto ext = make (true);
    const double keyed = gainWith (*ext, &key);
    const double quietKey = gainWith (*ext, &silent);
    INFO ("keyed " << keyed << " dB, silent key " << quietKey << " dB");
    CHECK (keyed < -4.0);
    CHECK (std::abs (quietKey) < 0.6);

    // The internal detector ignores the side-chain input entirely.
    auto internal = make (false);
    CHECK (std::abs (gainWith (*internal, &key)) < 0.6);
    // With no side-chain connected, an external band falls back to its own input (which is below the threshold here).
    auto disconnected = make (true);
    CHECK (std::abs (gainWith (*disconnected, nullptr)) < 0.6);

    // The telemetry shows the key spectrum when the analyzer SC trace is on.
    ext->setParam (fab::analyzerScIndex, 1.0f);
    auto l = main, r = main;
    run (*ext, l, r, 512, &key, &key);
    const auto tel = fab::readTelemetry (*ext);
    float scMax = -200.0f;
    for (const float v : tel.scSpectrumDb)
        scMax = std::max (scMax, v);
    CHECK (std::isfinite (scMax));
}

TEST_CASE ("Mr Fab-pi Spectral Dynamics tames a narrow resonance and spares its neighbours", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto spectral = [&] (float density = 0.5f)
    {
        auto fx = makeFx (sr, 1);
        setBand (*fx, 0, bell (3200.0f, 0.0f, 3.0f));
        setBandParam (*fx, 0, fab::bDynRange, -18.0f);
        setBandParam (*fx, 0, fab::bDynThresh, -40.0f);
        setBandParam (*fx, 0, fab::bSpectral, 1.0f);
        setBandParam (*fx, 0, fab::bSpecDensity, density);
        return fx;
    };

    auto fx = spectral();
    const double resonance = mixedToneDb (*fx, 3200.0, 0.2, 1000.0, 0.2, sr);
    const double neighbour = mixedToneDb (*fx, 1000.0, 0.2, 3200.0, 0.2, sr);
    INFO ("3.2 kHz " << resonance << " dB, 1 kHz " << neighbour << " dB");
    CHECK (resonance < -3.0);
    CHECK (resonance >= -18.6);
    CHECK (neighbour > -1.0);

    // A broad static cut around the same frequency takes the neighbour down much further.
    auto broad = makeFx (sr, 1);
    setBand (*broad, 0, bell (3200.0f, -12.0f, 0.3f));
    const double broadNeighbour = mixedToneDb (*broad, 1000.0, 0.2, 3200.0, 0.2, sr);
    INFO ("broad static cut moves 1 kHz by " << broadNeighbour << " dB");
    CHECK (broadNeighbour < -3.0);
    CHECK (neighbour > broadNeighbour + 2.0);

    // A quiet resonance (under the threshold) is left alone.
    auto quiet = spectral();
    CHECK (mixedToneDb (*quiet, 3200.0, 0.0008, 1000.0, 0.0008, sr) > -1.0);

    // The telemetry reports spectral activity and the band's movement.
    auto l = sine (48000, 3200.0, 0.2, sr), r = l;
    run (*fx, l, r);
    const auto tel = fab::readTelemetry (*fx);
    CHECK (tel.spectralActive);
    CHECK (tel.bandDynGainDb[0] < -1.0f);
    CHECK (fx->latencySamples() == fab::naturalPhaseLatencySamples + fab::spectralLatencySamples);
}

TEST_CASE ("Mr Fab-pi Spectral Dynamics responds to density, tilt, shelves and the external side-chain", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto make = [&] (fab::Shape shape = fab::Shape::bell)
    {
        auto fx = makeFx (sr, 1);
        BandSetup b;
        b.shape = shape; b.freq = 3200.0f; b.gain = 0.0f; b.q = 3.0f; b.slope = 12.0f;
        setBand (*fx, 0, b);
        setBandParam (*fx, 0, fab::bDynRange, -18.0f);
        setBandParam (*fx, 0, fab::bDynThresh, -40.0f);
        setBandParam (*fx, 0, fab::bSpectral, 1.0f);
        return fx;
    };

    // Density changes the selectivity: the outcome differs between the extremes and stays bounded.
    double byDensity[2];
    int i = 0;
    for (const float density : { 0.0f, 1.0f })
    {
        auto fx = make();
        setBandParam (*fx, 0, fab::bSpecDensity, density);
        byDensity[i] = mixedToneDb (*fx, 3200.0, 0.2, 1800.0, 0.2, sr);
        CHECK (std::isfinite (byDensity[i]));
        CHECK (byDensity[i] >= -18.6);
        ++i;
    }
    INFO ("density 0: " << byDensity[0] << " dB, density 1: " << byDensity[1] << " dB");
    CHECK (std::abs (byDensity[0] - byDensity[1]) > 0.25);

    // The 3 dB/oct tilt reshapes the detector level (about +5 dB at 3.2 kHz): with a manual threshold close to the tone's
    // own level, tilt on and off give different reductions.
    double biggest = 0.0;
    for (const float thresh : { -44.0f, -40.0f, -36.0f, -32.0f, -28.0f, -24.0f, -20.0f })
    {
        double byTilt[2];
        int t = 0;
        for (const float tilt : { 0.0f, 1.0f })
        {
            auto fx = make();
            setBandParam (*fx, 0, fab::bDynThresh, thresh);
            setBandParam (*fx, 0, fab::bSpecTilt, tilt);
            byTilt[t++] = mixedToneDb (*fx, 3200.0, 0.05, 1000.0, 0.05, sr);
            CHECK (std::isfinite (byTilt[t - 1]));
        }
        INFO ("threshold " << thresh << ": tilt off " << byTilt[0] << " dB, on " << byTilt[1] << " dB");
        CHECK (byTilt[1] <= byTilt[0] + 0.05);   // the pre-tilt raises the level at 3.2 kHz, so it never cuts less
        biggest = std::max (biggest, std::abs (byTilt[0] - byTilt[1]));
    }
    CHECK (biggest > 0.5);

    // A spectral shelf is allowed (Bell, Low Shelf and High Shelf) and cuts a loud tone inside the shelf region.
    for (const auto shape : { fab::Shape::lowShelf, fab::Shape::highShelf })
    {
        auto fx = make (shape);
        const double db = mixedToneDb (*fx, shape == fab::Shape::lowShelf ? 400.0 : 8000.0, 0.2, 3200.0, 0.0, sr);
        INFO ("shape " << static_cast<int> (shape) << " -> " << db);
        CHECK (std::isfinite (db));
        CHECK (db <= 0.6);
    }

    // External side-chain: a loud key at 3.2 kHz attenuates a quiet main tone; a silent key leaves it alone.
    const size_t total = 72000;
    const auto mainSig = sine (total, 3200.0, 0.02, sr);
    const auto keySig = sine (total, 3200.0, 0.5, sr);
    const std::vector<float> silent (total, 0.0f);
    const size_t window = cycleWindow (3200.0, sr);
    auto gainWith = [&] (const std::vector<float>* sc)
    {
        auto fx = make();
        setBandParam (*fx, 0, fab::bDynExtSc, 1.0f);
        auto l = mainSig, r = mainSig;
        run (*fx, l, r, 512, sc, sc);
        const size_t from = total - window;
        return toDb (std::abs (project (l, 3200.0, sr, from, window) / project (mainSig, 3200.0, sr, from, window)));
    };
    const double keyed = gainWith (&keySig);
    const double rest = gainWith (&silent);
    INFO ("keyed " << keyed << " dB, silent key " << rest << " dB");
    CHECK (keyed < -3.0);
    CHECK (std::abs (rest) < 0.8);
}

// ---------------------------------------------------------------------------------------------
// T05: character modes
// ---------------------------------------------------------------------------------------------

namespace
{
    struct CharacterRun
    {
        std::vector<float> out;
        size_t begin = 0, count = 0;
    };

    CharacterRun runCharacter (int character, int mode, double amp, double f0 = 1000.0, double sr = 48000.0)
    {
        auto fx = makeFx (sr, mode);
        fx->setParam (fab::characterModeIndex, static_cast<float> (character));
        setBand (*fx, 0, bell (5000.0f, 1.0f, 1.0f));   // an active band so the whole path runs
        prime (*fx);
        CharacterRun r;
        r.count = 24000;   // 500 whole cycles of 1 kHz at 48 kHz
        r.begin = static_cast<size_t> (fx->latencySamples()) + 24000;
        const size_t total = r.begin + r.count;
        auto l = sine (total, f0, amp, sr), rr = l;
        run (*fx, l, rr);
        r.out = l;
        return r;
    }
}

TEST_CASE ("Mr Fab-pi character: Clean is linear, Subtle adds harmonics, Warm adds more with no DC", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1 })
    {
        INFO ("mode " << mode);
        const auto clean = runCharacter (0, mode, 0.5);
        const auto subtle = runCharacter (1, mode, 0.5);
        const auto warm = runCharacter (2, mode, 0.5);
        REQUIRE (allFinite (clean.out));
        REQUIRE (allFinite (subtle.out));
        REQUIRE (allFinite (warm.out));

        const double thdClean = thdDb (clean.out, 1000.0, sr, clean.begin, clean.count);
        const double thdSubtle = thdDb (subtle.out, 1000.0, sr, subtle.begin, subtle.count);
        const double thdWarm = thdDb (warm.out, 1000.0, sr, warm.begin, warm.count);
        INFO ("THD clean " << thdClean << " dB, subtle " << thdSubtle << " dB, warm " << thdWarm << " dB");
        CHECK (thdClean < -90.0);
        CHECK (thdSubtle > -90.0);
        CHECK (thdSubtle < -20.0);   // subtle really is subtle
        CHECK (thdWarm > thdSubtle + 1.0);
        CHECK (thdWarm < -10.0);

        // Even (H2) and odd (H3) harmonics are both higher in Warm than in Subtle.
        const double h2s = harmonicDb (subtle.out, 1000.0, sr, subtle.begin, subtle.count, 2);
        const double h2w = harmonicDb (warm.out, 1000.0, sr, warm.begin, warm.count, 2);
        const double h3s = harmonicDb (subtle.out, 1000.0, sr, subtle.begin, subtle.count, 3);
        const double h3w = harmonicDb (warm.out, 1000.0, sr, warm.begin, warm.count, 3);
        INFO ("H2 subtle " << h2s << " warm " << h2w << "; H3 subtle " << h3s << " warm " << h3w);
        CHECK (h2w > h2s);
        CHECK (h3w > h3s);

        // No DC offset from the saturation.
        for (const auto* cr : { &clean, &subtle, &warm })
        {
            double dc = 0.0;
            for (size_t i = cr->begin; i < cr->begin + cr->count; ++i)
                dc += static_cast<double> (cr->out[i]);
            dc /= static_cast<double> (cr->count);
            CHECK (std::abs (dc) < 3.16e-5);   // -90 dBFS
        }

        // The fundamental stays within 3 dB of the input in every character.
        for (const auto* cr : { &clean, &subtle, &warm })
        {
            const double fund = std::abs (project (cr->out, 1000.0, sr, cr->begin, cr->count)) * 2.0 / static_cast<double> (cr->count);
            CHECK (toDb (fund / 0.5) == Approx (0.0).margin (3.0));
        }
    }
}

TEST_CASE ("Mr Fab-pi character modes stay silent and DC free on silence and on a quiet signal", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int character : { 0, 1, 2 })
    {
        INFO ("character " << character);
        auto fx = makeFx (sr, 1);
        fx->setParam (fab::characterModeIndex, static_cast<float> (character));
        setBand (*fx, 0, bell (2000.0f, 3.0f));
        std::vector<float> l (24000, 0.0f), r (24000, 0.0f);
        run (*fx, l, r);
        CHECK (peakOf (l) < 1.0e-7f);
        CHECK (peakOf (r) < 1.0e-7f);

        // A quiet signal comes out nearly linear whatever the character (the saturation scales with level).
        const auto quiet = runCharacter (character, 1, 0.003);
        CHECK (thdDb (quiet.out, 1000.0, sr, quiet.begin, quiet.count) < -40.0);
        // Hot input stays bounded.
        const auto hot = runCharacter (character, 1, 0.95);
        REQUIRE (allFinite (hot.out));
        CHECK (peakOf (hot.out) < 4.0f);
    }
}

// ---------------------------------------------------------------------------------------------
// T06: per-band routing and immersive layouts
// ---------------------------------------------------------------------------------------------

namespace
{
    struct Routed
    {
        std::vector<float> inL, inR, outL, outR;
    };

    Routed routeBand (fab::Place place, const std::vector<float>& inL, const std::vector<float>& inR, int mode = 0, float gain = 9.0f)
    {
        auto fx = makeFx (48000.0, mode);
        BandSetup b = bell (1000.0f, gain, 1.0f);
        b.place = place;
        setBand (*fx, 0, b);
        prime (*fx);
        Routed r;
        r.inL = inL; r.inR = inR;
        r.outL = inL; r.outR = inR;
        run (*fx, r.outL, r.outR, 300);
        return r;
    }
}

TEST_CASE ("Mr Fab-pi Left and Right placement leave the other channel bit-identical", "[dsp][mrFabPi][fabpi]")
{
    const auto a = noise (16000, 21u, 0.3), b = noise (16000, 22u, 0.3);
    const auto onlyLeft = routeBand (fab::Place::left, a, b);
    CHECK (maxDiff (onlyLeft.outR, b, 0, 0, b.size()) == 0.0f);
    CHECK (maxDiff (onlyLeft.outL, a, 0, 0, a.size()) > 0.05f);

    const auto onlyRight = routeBand (fab::Place::right, a, b);
    CHECK (maxDiff (onlyRight.outL, a, 0, 0, a.size()) == 0.0f);
    CHECK (maxDiff (onlyRight.outR, b, 0, 0, b.size()) > 0.05f);

    // Natural and Linear phase: the untouched channel is exactly the dry signal delayed by the reported latency (full-band noise).
    for (const int mode : { 1, 2 })
    {
        INFO ("mode " << mode);
        auto probe = makeFx (48000.0, mode);
        prime (*probe);
        const size_t lat = static_cast<size_t> (probe->latencySamples());
        const auto big = noise (16000 + lat, 24u + static_cast<std::uint32_t> (mode), 0.3), big2 = noise (16000 + lat, 28u, 0.3);
        const auto left = routeBand (fab::Place::left, big, big2, mode);
        CHECK (maxDiff (left.outR, big2, lat, 0, big2.size() - lat) < kNullLinear);
        CHECK (maxDiff (left.outL, big, lat, 4000, big.size() - lat) > 0.05f);
        const auto right = routeBand (fab::Place::right, big, big2, mode);
        CHECK (maxDiff (right.outL, big, lat, 0, big.size() - lat) < kNullLinear);
        CHECK (maxDiff (right.outR, big2, lat, 4000, big2.size() - lat) > 0.05f);
    }

    // Stereo placement treats both channels the same.
    const auto same = noise (16000, 23u, 0.3);
    const auto both = routeBand (fab::Place::stereo, same, same);
    CHECK (maxDiff (both.outL, both.outR, 0, 0, same.size()) < 1.0e-7f);
    CHECK (maxDiff (both.outL, same, 0, 0, same.size()) > 0.05f);
}

TEST_CASE ("Mr Fab-pi Mid and Side placement null on the opposite component", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    const auto x = noise (24000, 31u, 0.3);
    std::vector<float> negX (x.size());
    for (size_t i = 0; i < x.size(); ++i)
        negX[i] = -x[i];

    // Mid only on a pure Side signal (L = -R): nothing changes.
    const auto midOnSide = routeBand (fab::Place::mid, x, negX);
    CHECK (maxDiff (midOnSide.outL, x, 0, 0, x.size()) < 1.0e-5f);   // below -100 dBFS
    CHECK (maxDiff (midOnSide.outR, negX, 0, 0, x.size()) < 1.0e-5f);
    {
        // Natural phase: the same null, against the signal delayed by 16 samples.
        const auto natural = routeBand (fab::Place::mid, x, negX, 1);
        CHECK (maxDiff (natural.outL, x, 16, 0, x.size() - 16) < 1.0e-5f);
        CHECK (maxDiff (natural.outR, negX, 16, 0, x.size() - 16) < 1.0e-5f);
        const auto naturalSide = routeBand (fab::Place::side, x, x, 1);
        CHECK (maxDiff (naturalSide.outL, x, 16, 0, x.size() - 16) < 1.0e-5f);
    }
    // Side only on a pure Mono signal (L = R): nothing changes.
    const auto sideOnMono = routeBand (fab::Place::side, x, x);
    CHECK (maxDiff (sideOnMono.outL, x, 0, 0, x.size()) < 1.0e-5f);
    CHECK (maxDiff (sideOnMono.outR, x, 0, 0, x.size()) < 1.0e-5f);

    // The wanted component does move, by the band's gain.
    auto tone = sine (48000, 1000.0, 0.25, sr);
    std::vector<float> negTone (tone.size());
    for (size_t i = 0; i < tone.size(); ++i)
        negTone[i] = -tone[i];
    const size_t window = cycleWindow (1000.0, sr);
    auto gainOf = [&] (const std::vector<float>& out, const std::vector<float>& in)
    {
        return toDb (std::abs (project (out, 1000.0, sr, 24000, window) / project (in, 1000.0, sr, 24000, window)));
    };
    const auto midOnMono = routeBand (fab::Place::mid, tone, tone);
    CHECK (gainOf (midOnMono.outL, tone) == Approx (9.0).margin (0.2));
    CHECK (maxDiff (midOnMono.outL, midOnMono.outR, 0, 0, tone.size()) < 1.0e-6f);   // stays mono
    const auto sideOnSide = routeBand (fab::Place::side, tone, negTone);
    CHECK (gainOf (sideOnSide.outL, tone) == Approx (9.0).margin (0.2));
    CHECK (gainOf (sideOnSide.outR, negTone) == Approx (9.0).margin (0.2));

    // Mid and side bands together on mixed material behave like the sum of two independent branches.
    auto fx = makeFx (sr, 0);
    BandSetup m = bell (1000.0f, 6.0f), s = bell (1000.0f, -6.0f);
    m.place = fab::Place::mid;
    s.place = fab::Place::side;
    setBand (*fx, 0, m);
    setBand (*fx, 1, s);
    auto l = sine (48000, 1000.0, 0.25, sr, 0.0), r = sine (48000, 1000.0, 0.1, sr, 0.0);
    const auto l0 = l, r0 = r;
    run (*fx, l, r);
    // M = (L + R) / 2 gets +6 dB, S = (L - R) / 2 gets -6 dB.
    const double gM = std::pow (10.0, 6.0 / 20.0), gS = std::pow (10.0, -6.0 / 20.0);
    double worst = 0.0;
    for (size_t i = 30000; i < 40000; ++i)
    {
        const double M = 0.5 * (static_cast<double> (l0[i]) + r0[i]) * gM, S = 0.5 * (static_cast<double> (l0[i]) - r0[i]) * gS;
        worst = std::max (worst, std::abs (static_cast<double> (l[i]) - (M + S)));
        worst = std::max (worst, std::abs (static_cast<double> (r[i]) - (M - S)));
    }
    INFO ("worst error against the explicit M/S model " << worst);
    CHECK (worst < 0.01);
}

namespace
{
    constexpr size_t kMcTotal = 12288, kMcBegin = 4096, kMcCount = 8160;   // 170 whole cycles of 1 kHz at 48 kHz

    std::set<int> touchedBy (fab::Place place, int numChannels)
    {
        std::set<int> s;
        for (int c = 0; c < numChannels; ++c)
            if (fab::placementTouchesChannel (static_cast<int> (place), c, numChannels))
                s.insert (c);
        return s;
    }

    /** Runs processMultichannel with one band on `place` and returns the set of channels that moved (about +6 dB). */
    std::set<int> movedBy (fab::Place place, int numChannels)
    {
        auto fx = makeFx (48000.0, 0);
        BandSetup b = bell (1000.0f, 6.0f, 0.7f);
        b.place = place;
        setBand (*fx, 0, b);
        const auto tone = sine (kMcTotal, 1000.0, 0.25, 48000.0);
        std::vector<std::vector<float>> ch (static_cast<size_t> (numChannels), tone);
        std::vector<float*> ptr;
        for (auto& c : ch)
            ptr.push_back (c.data());
        std::vector<float*> blockPtr (ptr.size());
        for (size_t pos = 0; pos < kMcTotal; pos += 1024)
        {
            for (size_t c = 0; c < ptr.size(); ++c)
                blockPtr[c] = ptr[c] + pos;
            fab::processMultichannel (*fx, blockPtr.data(), numChannels, static_cast<int> (std::min<size_t> (1024, kMcTotal - pos)));
        }
        std::set<int> moved;
        for (int c = 0; c < numChannels; ++c)
        {
            REQUIRE (allFinite (ch[static_cast<size_t> (c)]));
            const auto in = project (tone, 1000.0, 48000.0, kMcBegin, kMcCount);
            const auto out = project (ch[static_cast<size_t> (c)], 1000.0, 48000.0, kMcBegin, kMcCount);
            const double db = toDb (std::abs (out / in));
            if (db > 4.0)
                moved.insert (c);
            else
                CHECK (maxDiff (ch[static_cast<size_t> (c)], tone, 0, 0, kMcTotal) < kNullLinear);   // untouched means untouched
        }
        return moved;
    }
}

TEST_CASE ("Mr Fab-pi immersive 9.1.6 placement touches exactly the channels it names", "[dsp][mrFabPi][fabpi]")
{
    constexpr int n = 16;
    const auto lfe = touchedBy (fab::Place::lfe, n);
    const auto centre = touchedBy (fab::Place::center, n);
    const auto heights = touchedBy (fab::Place::heights, n);
    const auto lr = touchedBy (fab::Place::lr, n);
    const auto lss = touchedBy (fab::Place::lssRss, n);
    const auto lsr = touchedBy (fab::Place::lsrRsr, n);
    const auto all = touchedBy (fab::Place::all, n);

    CHECK (lfe.size() == 1);
    CHECK (centre.size() == 1);
    CHECK (heights.size() == 6);
    CHECK (lr.size() == 2);
    CHECK (lss.size() == 2);
    CHECK (lsr.size() == 2);
    CHECK (all.size() >= 15);   // everything, with the LFE optional
    for (const int c : lfe)
        CHECK (centre.count (c) == 0);
    for (const int c : heights)
    {
        CHECK (lfe.count (c) == 0);
        CHECK (centre.count (c) == 0);
        CHECK (lr.count (c) == 0);
        CHECK (lss.count (c) == 0);
        CHECK (lsr.count (c) == 0);
    }
    for (const int c : lr)
        CHECK (lss.count (c) == 0);
    for (const int c : lss)
        CHECK (lsr.count (c) == 0);

    // The audio agrees with the map: LFE only moves the LFE, Center only the Center, Heights only the heights.
    CHECK (movedBy (fab::Place::lfe, n) == lfe);
    CHECK (movedBy (fab::Place::center, n) == centre);
    CHECK (movedBy (fab::Place::heights, n) == heights);
    CHECK (movedBy (fab::Place::lr, n) == lr);
    CHECK (movedBy (fab::Place::lssRss, n) == lss);
    CHECK (movedBy (fab::Place::lsrRsr, n) == lsr);
    const auto movedAll = movedBy (fab::Place::all, n);
    CHECK (movedAll == all);
    CHECK (movedAll.size() >= 15);
}

TEST_CASE ("Mr Fab-pi multichannel layouts: mono, stereo, 5.1, 7.1.4", "[dsp][mrFabPi][fabpi]")
{
    // Mono: a stereo-placement band acts on the only channel.
    CHECK (movedBy (fab::Place::stereo, 1) == std::set<int> { 0 });
    CHECK (movedBy (fab::Place::all, 1) == std::set<int> { 0 });

    // 5.1
    {
        const auto lfe = touchedBy (fab::Place::lfe, 6);
        const auto centre = touchedBy (fab::Place::center, 6);
        const auto heights = touchedBy (fab::Place::heights, 6);
        CHECK (lfe.size() == 1);
        CHECK (centre.size() == 1);
        CHECK (heights.empty());
        CHECK (movedBy (fab::Place::lfe, 6) == lfe);
        CHECK (movedBy (fab::Place::center, 6) == centre);
        CHECK (touchedBy (fab::Place::lr, 6).size() == 2);
    }
    // 7.1.4
    {
        const auto lfe = touchedBy (fab::Place::lfe, 12);
        const auto heights = touchedBy (fab::Place::heights, 12);
        CHECK (lfe.size() == 1);
        CHECK (heights.size() == 4);
        CHECK (movedBy (fab::Place::lfe, 12) == lfe);
        CHECK (movedBy (fab::Place::heights, 12) == heights);
        CHECK (touchedBy (fab::Place::lssRss, 12).size() == 2);
        CHECK (touchedBy (fab::Place::lsrRsr, 12).size() == 2);
    }
    // The multichannel path matches the stereo path for a stereo layout.
    auto viaStereo = makeFx (48000.0, 0);
    auto viaMulti = makeFx (48000.0, 0);
    for (auto* fx : { viaStereo.get(), viaMulti.get() })
    {
        BandSetup b = bell (1500.0f, 5.0f, 1.2f);
        b.place = fab::Place::left;
        setBand (*fx, 0, b);
    }
    auto l = noise (8192, 41u, 0.3), r = noise (8192, 42u, 0.3);
    auto ml = l, mr = r;
    run (*viaStereo, l, r, 512);
    float* ptrs[2] { ml.data(), mr.data() };
    for (size_t pos = 0; pos < ml.size(); pos += 512)
    {
        float* block[2] { ptrs[0] + pos, ptrs[1] + pos };
        fab::processMultichannel (*viaMulti, block, 2, 512);
    }
    CHECK (maxDiff (ml, l, 0, 0, l.size()) < 1.0e-4f);
    CHECK (maxDiff (mr, r, 0, 0, r.size()) < 1.0e-7f);
}

// ---------------------------------------------------------------------------------------------
// T07: output stage
// ---------------------------------------------------------------------------------------------

TEST_CASE ("Mr Fab-pi Gain Scale flattens or doubles gains but leaves cuts alone", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto make = [&] (float scale)
    {
        auto fx = makeFx (sr, 0);
        fx->setParam (fab::gainScaleIndex, scale);
        setBand (*fx, 0, bell (1000.0f, 4.0f, 1.0f));
        BandSetup ls; ls.shape = fab::Shape::lowShelf; ls.freq = 150.0f; ls.gain = 3.0f;
        setBand (*fx, 1, ls);
        BandSetup hs; hs.shape = fab::Shape::highShelf; hs.freq = 6000.0f; hs.gain = -2.0f;
        setBand (*fx, 2, hs);
        BandSetup ft; ft.shape = fab::Shape::flatTilt; ft.freq = 1000.0f; ft.gain = 4.0f;
        setBand (*fx, 3, ft);
        BandSetup lc; lc.shape = fab::Shape::lowCut; lc.freq = 60.0f; lc.slope = 24.0f;
        setBand (*fx, 4, lc);
        BandSetup hc; hc.shape = fab::Shape::highCut; hc.freq = 14000.0f; hc.slope = 24.0f;
        setBand (*fx, 5, hc);
        return fx;
    };

    auto unity = make (1.0f);
    auto flat = make (0.0f);
    auto doubled = make (2.0f);
    // Gain Scale 0: all the gain bands are flat, the cuts are still there.
    for (int b = 0; b < 4; ++b)
        for (const double f : { 50.0, 1000.0, 9000.0 })
            CHECK (std::abs (fab::evaluateBandMagnitudeDb (*flat, b, f, sr)) < 1.0e-6);
    CHECK (fab::evaluateBandMagnitudeDb (*flat, 4, 30.0, sr) < -10.0);
    CHECK (fab::evaluateBandMagnitudeDb (*flat, 5, 20000.0, sr) < -3.0);
    CHECK (fab::evaluateMagnitudeDb (*flat, 1000.0, sr) == Approx (0.0).margin (0.05));
    CHECK (fab::evaluateMagnitudeDb (*flat, 30.0, sr) < -10.0);
    // The cuts are identical at any scale.
    for (const double f : { 30.0, 60.0, 14000.0, 20000.0 })
    {
        CHECK (fab::evaluateBandMagnitudeDb (*doubled, 4, f, sr) == Approx (fab::evaluateBandMagnitudeDb (*unity, 4, f, sr)).margin (1.0e-9));
        CHECK (fab::evaluateBandMagnitudeDb (*doubled, 5, f, sr) == Approx (fab::evaluateBandMagnitudeDb (*unity, 5, f, sr)).margin (1.0e-9));
    }
    // Gain Scale 2: the bell, shelves and tilt carry twice their dB at the centre.
    CHECK (fab::evaluateBandMagnitudeDb (*doubled, 0, 1000.0, sr) == Approx (8.0).margin (0.05));
    CHECK (fab::evaluateBandMagnitudeDb (*unity, 0, 1000.0, sr) == Approx (4.0).margin (0.05));
    CHECK (fab::evaluateBandMagnitudeDb (*doubled, 1, 20.0, sr) == Approx (2.0 * fab::evaluateBandMagnitudeDb (*unity, 1, 20.0, sr)).margin (0.2));
    CHECK (fab::evaluateBandMagnitudeDb (*doubled, 2, 20000.0, sr) == Approx (2.0 * fab::evaluateBandMagnitudeDb (*unity, 2, 20000.0, sr)).margin (0.2));
    CHECK (fab::evaluateBandMagnitudeDb (*doubled, 3, 8000.0, sr) == Approx (2.0 * fab::evaluateBandMagnitudeDb (*unity, 3, 8000.0, sr)).margin (0.2));

    // And the audio does the same: Gain Scale 0 puts a 1 kHz tone back to 0 dB, 2 doubles the bell.
    CHECK (std::abs (toneThrough (*flat, 1000.0, sr).db) < 0.1);
    CHECK (toneThrough (*doubled, 1000.0, sr).db - toneThrough (*unity, 1000.0, sr).db == Approx (4.0).margin (0.3));
    CHECK (toneThrough (*flat, 30.0, sr).db < -10.0);
}

TEST_CASE ("Mr Fab-pi Auto Gain pulls a boosted EQ back toward unity", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto make = [&] (bool autoGain)
    {
        auto fx = makeFx (sr, 0);
        setBand (*fx, 0, bell (100.0f, 9.0f, 0.5f));
        setBand (*fx, 1, bell (3000.0f, 9.0f, 0.5f));
        BandSetup hs; hs.shape = fab::Shape::highShelf; hs.freq = 8000.0f; hs.gain = 5.0f;
        setBand (*fx, 2, hs);
        fx->setParam (fab::autoGainIndex, autoGain ? 1.0f : 0.0f);
        return fx;
    };
    auto off = make (false);
    auto on = make (true);
    CHECK (fab::autoGainMakeupDb (*off, sr) == 0.0);
    const double makeup = fab::autoGainMakeupDb (*on, sr);
    INFO ("makeup " << makeup);
    CHECK (makeup < -2.0);
    CHECK (makeup >= -36.0);

    auto levelChange = [&] (Effect& fx)
    {
        const auto in = noise (96000, 55u, 0.2);
        auto l = in, r = in;
        run (fx, l, r);
        return toDb (rms (l, 48000, l.size()) / rms (in, 48000, in.size()));
    };
    const double plain = levelChange (*off);
    const double compensated = levelChange (*on);
    INFO ("without " << plain << " dB, with " << compensated << " dB");
    CHECK (plain > 3.0);
    CHECK (std::abs (compensated) < std::abs (plain) - 1.5);
    CHECK (std::abs (compensated) < 3.0);
    CHECK (fab::readTelemetry (*on).autoGainDb == Approx (static_cast<float> (makeup)).margin (1.0f));

    // A cut-only EQ makes the opposite correction.
    auto cut = makeFx (sr, 0);
    setBand (*cut, 0, bell (1000.0f, -9.0f, 0.5f));
    cut->setParam (fab::autoGainIndex, 1.0f);
    CHECK (fab::autoGainMakeupDb (*cut, sr) > 1.0);
}

TEST_CASE ("Mr Fab-pi Phase Invert flips polarity in every mode", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1, 2 })
    {
        INFO ("mode " << mode);
        auto fx = makeFx (sr, mode);
        fx->setParam (fab::phaseInvertIndex, 1.0f);
        prime (*fx);
        const size_t lat = static_cast<size_t> (fx->latencySamples());
        const auto in = noise (24000 + lat, 61u, 0.4);
        auto l = in, r = in;
        run (*fx, l, r, 500);
        double worst = 0.0;
        for (size_t i = 4000; i + lat < in.size(); ++i)
            worst = std::max (worst, static_cast<double> (std::fabs (l[i + lat] + in[i])));
        INFO ("worst output + dry " << worst);
        CHECK (worst < kNullLinear);
    }

    // With an EQ the inverted output is exactly the negated output.
    auto a = makeFx (sr, 0);
    auto b = makeFx (sr, 0);
    b->setParam (fab::phaseInvertIndex, 1.0f);
    for (auto* fx : { a.get(), b.get() })
        setBand (*fx, 0, bell (900.0f, 6.0f, 1.5f));
    const auto in = noise (24000, 62u, 0.3);
    auto la = in, ra = in, lb = in, rb = in;
    run (*a, la, ra);
    run (*b, lb, rb);
    double worst = 0.0;
    for (size_t i = 4000; i < in.size(); ++i)
        worst = std::max (worst, static_cast<double> (std::fabs (la[i] + lb[i])));
    CHECK (worst < kNullLinear);
    CHECK (peakOf (la) > 0.1f);
}

TEST_CASE ("Mr Fab-pi Output Gain, silence floor and pan", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto tone = sine (48000, 1000.0, 0.25, sr);
    auto render = [&] (Effect& fx, const std::vector<float>& l0, const std::vector<float>& r0)
    {
        Routed r;
        r.outL = l0; r.outR = r0;
        run (fx, r.outL, r.outR);
        return r;
    };

    for (const float db : { -12.0f, -6.0f, 6.0f, 12.0f, 24.0f })
    {
        auto fx = makeFx (sr, 0);
        fx->setParam (fab::outputGainDbIndex, db);
        CHECK (toneThrough (*fx, 1000.0, sr).db == Approx (db).margin (0.02));
    }

    // At or below -95.5 dB the output is exactly silent once the short glide has settled.
    for (const float db : { -95.5f, -96.0f })
    {
        auto fx = makeFx (sr, 0);
        fx->setParam (fab::outputGainDbIndex, db);
        const auto r = render (*fx, tone, tone);
        CHECK (peakOf (r.outL, 4800) == 0.0f);
        CHECK (peakOf (r.outR, 4800) == 0.0f);
    }
    {
        auto fx = makeFx (sr, 0);
        fx->setParam (fab::outputGainDbIndex, -90.0f);
        const auto r = render (*fx, tone, tone);
        CHECK (peakOf (r.outL, 4800) > 0.0f);
        CHECK (peakOf (r.outL, 4800) < 1.0e-4f);
    }

    // L/R pan: hard left silences the right channel and keeps the left at (about) its level.
    {
        auto left = makeFx (sr, 0);
        left->setParam (fab::outputPanIndex, -1.0f);
        const auto r = render (*left, tone, tone);
        CHECK (peakOf (r.outR, 9600) < 1.0e-3f);
        CHECK (peakOf (r.outL, 9600) > 0.9f * 0.25f);
        CHECK (peakOf (r.outL, 9600) < 1.5f * 0.25f);
        auto right = makeFx (sr, 0);
        right->setParam (fab::outputPanIndex, 1.0f);
        const auto rr = render (*right, tone, tone);
        CHECK (peakOf (rr.outL, 9600) < 1.0e-3f);
        CHECK (peakOf (rr.outR, 9600) > 0.9f * 0.25f);
        CHECK (peakOf (rr.outR, 9600) < 1.5f * 0.25f);
        auto centre = makeFx (sr, 0);
        const auto rc = render (*centre, tone, tone);
        CHECK (maxDiff (rc.outL, tone, 0, 0, tone.size()) == 0.0f);
        CHECK (maxDiff (rc.outR, tone, 0, 0, tone.size()) == 0.0f);
    }

    // Pan is symmetric: hard left on L equals hard right on R.
    {
        auto a = makeFx (sr, 0);
        auto b = makeFx (sr, 0);
        a->setParam (fab::outputPanIndex, -0.5f);
        b->setParam (fab::outputPanIndex, 0.5f);
        const auto ra = render (*a, tone, tone);
        const auto rb = render (*b, tone, tone);
        CHECK (maxDiff (ra.outL, rb.outR, 0, 0, tone.size()) < 1.0e-6f);
        CHECK (maxDiff (ra.outR, rb.outL, 0, 0, tone.size()) < 1.0e-6f);
        CHECK (peakOf (ra.outL, 9600) > peakOf (ra.outR, 9600));
    }

    // M/S pan moves the balance between Mid and Side: on a mono signal one extreme removes the Mid, the other keeps it.
    {
        auto minus = makeFx (sr, 0);
        auto plus = makeFx (sr, 0);
        for (auto* fx : { minus.get(), plus.get() })
            fx->setParam (fab::outputPanModeIndex, 1.0f);
        minus->setParam (fab::outputPanIndex, -1.0f);
        plus->setParam (fab::outputPanIndex, 1.0f);
        const auto rm = render (*minus, tone, tone);
        const auto rp = render (*plus, tone, tone);
        const float pm = peakOf (rm.outL, 9600), pp = peakOf (rp.outL, 9600);
        INFO ("M/S pan -1 peak " << pm << ", +1 peak " << pp);
        CHECK (std::min (pm, pp) < 0.05f * 0.25f);
        CHECK (std::max (pm, pp) > 0.9f * 0.25f);
        // Mono stays mono at every pan position.
        CHECK (maxDiff (rm.outL, rm.outR, 0, 0, tone.size()) < 1.0e-6f);
        CHECK (maxDiff (rp.outL, rp.outR, 0, 0, tone.size()) < 1.0e-6f);
        // Centre M/S pan is unity.
        auto centre = makeFx (sr, 0);
        centre->setParam (fab::outputPanModeIndex, 1.0f);
        const auto rc = render (*centre, tone, tone);
        CHECK (maxDiff (rc.outL, tone, 0, 0, tone.size()) < 1.0e-6f);
    }
}

TEST_CASE ("Mr Fab-pi Solo isolates the band's own range", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    auto make = [&] (BandSetup b, float level = 0.0f)
    {
        auto fx = makeFx (sr, 0);
        setBand (*fx, 0, bell (6000.0f, -3.0f, 1.0f));   // an unrelated band that solo must not audition
        setBand (*fx, 3, b);
        fx->setParam (fab::soloBandIndex, 3.0f);
        fx->setParam (fab::soloLevelDbIndex, level);
        return fx;
    };

    {
        BandSetup b = bell (1000.0f, 0.0f, 4.0f);
        auto fx = make (b);
        const auto centre = toneThrough (*fx, 1000.0, sr);
        CHECK (std::abs (centre.db) < 3.0);
        CHECK (toneThrough (*fx, 100.0, sr).db < -12.0);
        CHECK (toneThrough (*fx, 10000.0, sr).db < -12.0);
        // Solo Level lowers the audition.
        auto quiet = make (b, -6.0f);
        CHECK (toneThrough (*quiet, 1000.0, sr).db == Approx (centre.db - 6.0).margin (1.5));
        auto loud = make (b, 6.0f);
        CHECK (toneThrough (*loud, 1000.0, sr).db == Approx (centre.db + 6.0).margin (1.5));
        // Solo off: everything passes again.
        fx->setParam (fab::soloBandIndex, -1.0f);
        CHECK (std::abs (toneThrough (*fx, 100.0, sr).db) < 0.5);
    }
    {
        // A Low Cut auditions what it cuts away.
        BandSetup b;
        b.shape = fab::Shape::lowCut; b.freq = 1000.0f; b.slope = 24.0f;
        auto fx = make (b);
        CHECK (toneThrough (*fx, 100.0, sr).db > -3.0);
        CHECK (toneThrough (*fx, 5000.0, sr).db < -15.0);
    }
    {
        // A High Cut auditions the top it removes.
        BandSetup b;
        b.shape = fab::Shape::highCut; b.freq = 1000.0f; b.slope = 24.0f;
        auto fx = make (b);
        CHECK (toneThrough (*fx, 5000.0, sr).db > -3.0);
        CHECK (toneThrough (*fx, 100.0, sr).db < -15.0);
    }
    {
        // Shelf: the shelf's own region is heard, the far end is not.
        BandSetup b;
        b.shape = fab::Shape::highShelf; b.freq = 4000.0f; b.gain = 6.0f;
        auto fx = make (b);
        const auto top = toneThrough (*fx, 10000.0, sr);
        const auto bottom = toneThrough (*fx, 100.0, sr);
        CHECK (top.db > bottom.db + 12.0);
    }
}

TEST_CASE ("Mr Fab-pi bypass is a click-free, PDC-aligned true bypass in every mode", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1, 2 })
    {
        INFO ("mode " << mode);
        auto fx = makeFx (sr, mode);
        if (mode == 2)
            fx->setParam (fab::linearResolutionIndex, 0.0f);
        setBand (*fx, 0, bell (1000.0f, 12.0f, 1.0f));
        BandSetup hs; hs.shape = fab::Shape::highShelf; hs.freq = 5000.0f; hs.gain = -6.0f;
        setBand (*fx, 1, hs);
        prime (*fx);
        const int latActive = fx->latencySamples();
        fx->setParam (fab::activeIndex, 0.0f);
        prime (*fx);
        CHECK (fx->latencySamples() == latActive);   // the delay never changes, so the PDC stays put
        fx->setParam (fab::activeIndex, 1.0f);
        prime (*fx);

        // Dry noise: after the fade the bypassed output nulls against the delayed input.
        {
            const size_t lat = static_cast<size_t> (latActive);
            const auto in = noise (48000, 71u, 0.4);
            auto l = in, r = in;
            const size_t switchAt = 12288;
            for (size_t pos = 0; pos < in.size(); pos += 256)
            {
                if (pos == switchAt)
                    fx->setParam (fab::activeIndex, 0.0f);
                fx->process (l.data() + pos, r.data() + pos, static_cast<int> (std::min<size_t> (256, in.size() - pos)), nullptr, nullptr, 120.0);
            }
            REQUIRE (allFinite (l));
            // 30 ms after the switch (plus the delay) the bypass equals the aligned dry signal.
            const size_t settled = switchAt + 1440 + lat;
            double worst = 0.0;
            for (size_t i = settled; i < in.size() - 1; ++i)
                worst = std::max (worst, static_cast<double> (std::fabs (l[i] - in[i - lat])));
            INFO ("bypass null " << worst);
            CHECK (worst < kNullLinear);
            // Before the switch the EQ was really working.
            double activeDiff = 0.0;
            for (size_t i = 4000; i < switchAt - 256; ++i)
                activeDiff = std::max (activeDiff, static_cast<double> (std::fabs (l[i + lat] - in[i])));
            CHECK (activeDiff > 0.1);
            // Switching back on: the fade-in is also click free and the EQ comes back.
            fx->setParam (fab::activeIndex, 1.0f);
        }

        // Click-free: switching a +12 dB boosted tone off at its peak never jumps.
        {
            auto fx2 = makeFx (sr, mode);
            if (mode == 2)
                fx2->setParam (fab::linearResolutionIndex, 0.0f);
            setBand (*fx2, 0, bell (1000.0f, 12.0f, 1.0f));
            prime (*fx2);
            const size_t lat = static_cast<size_t> (fx2->latencySamples());
            const size_t total = 30000 + lat;
            auto l = sine (total, 1000.0, 0.25, sr), r = l;
            const size_t switchAt = 48 * 250 + 12;   // a sample at the peak of the 1 kHz sine
            for (size_t pos = 0; pos < total;)
            {
                size_t len = std::min<size_t> (256, total - pos);
                if (pos < switchAt && pos + len > switchAt)
                    len = switchAt - pos;
                if (pos == switchAt)
                    fx2->setParam (fab::activeIndex, 0.0f);
                fx2->process (l.data() + pos, r.data() + pos, static_cast<int> (len), nullptr, nullptr, 120.0);
                pos += len;
            }
            double worstStep = 0.0;
            for (size_t i = lat + 6000; i + 1 < total; ++i)
                worstStep = std::max (worstStep, static_cast<double> (std::fabs (l[i + 1] - l[i])));
            INFO ("largest sample step " << worstStep);
            CHECK (worstStep < 0.2);   // a hard switch from the boosted peak to the dry level would step by about 0.75
        }
    }

    // The same bypass holds for the second channel and the sidechain does not leak into the output.
    auto fx = makeFx (sr, 0);
    setBand (*fx, 0, bell (1000.0f, 12.0f));
    fx->setParam (fab::activeIndex, 0.0f);
    const auto a = noise (24000, 81u, 0.3), b = noise (24000, 82u, 0.3);
    auto l = a, r = b;
    const auto key = noise (24000, 83u, 0.9);
    run (*fx, l, r, 512, &key, &key);
    CHECK (maxDiff (l, a, 0, 2400, a.size()) < kNullLinear);
    CHECK (maxDiff (r, b, 0, 2400, b.size()) < kNullLinear);
}

// ---------------------------------------------------------------------------------------------
// T08: text parser, EQ Match, state, robustness
// ---------------------------------------------------------------------------------------------

TEST_CASE ("Mr Fab-pi parseFrequencyText reads numbers, kHz and note names", "[dsp][mrFabPi][fabpi]")
{
    auto hz = [] (const char* text) { return fab::parseFrequencyText (text); };
    REQUIRE (hz ("100").has_value());
    CHECK (*hz ("100") == Approx (100.0));
    CHECK (*hz ("1k") == Approx (1000.0));
    CHECK (*hz ("2.5k") == Approx (2500.0));
    CHECK (*hz ("2.5 kHz") == Approx (2500.0));
    CHECK (*hz ("440hz") == Approx (440.0));
    CHECK (*hz ("  250  ") == Approx (250.0));
    CHECK (*hz ("0.5k") == Approx (500.0));
    CHECK (*hz ("20000") == Approx (20000.0));

    REQUIRE (hz ("A4").has_value());
    CHECK (*hz ("A4") == Approx (440.0).margin (1.0e-6));
    CHECK (*hz ("a4") == Approx (440.0).margin (1.0e-6));
    CHECK (*hz ("C4") == Approx (261.6256).margin (0.01));
    CHECK (*hz ("A0") == Approx (27.5).margin (1.0e-6));
    CHECK (*hz ("C8") == Approx (4186.009).margin (0.01));
    CHECK (*hz ("A5") == Approx (880.0).margin (1.0e-6));
    CHECK (*hz ("Bb3") == Approx (*hz ("A#3")).margin (1.0e-6));

    // Cents after the note.
    const double cSharp3 = 440.0 * std::pow (2.0, (49.0 - 69.0 + 0.13) / 12.0);
    REQUIRE (hz ("C#3+13").has_value());
    CHECK (std::abs (*hz ("C#3+13") - cSharp3) < 0.1);
    const double dSharp5 = 440.0 * std::pow (2.0, (75.0 - 69.0 - 0.05) / 12.0);
    REQUIRE (hz ("D#5 -5").has_value());
    CHECK (std::abs (*hz ("D#5 -5") - dSharp5) < 0.1);
    CHECK (*hz ("A4+0") == Approx (440.0).margin (1.0e-6));
    CHECK (*hz ("A4+50") > 440.0);
    CHECK (*hz ("A4-50") < 440.0);
    CHECK (*hz ("A4+100") == Approx (*hz ("A#4")).margin (1.0e-6));

    // Not frequencies.
    for (const char* bad : { "", "   ", "abc", "H4", "hello", "k", "1kk", "A", "A#", "C#x", "H", "-5", "0", "nan", "inf", "1e999k", "12 apples",
                             "A4+", "A4 +x", "C99", "##", "1.2.3k" })
    {
        INFO ("input '" << bad << "'");
        CHECK_FALSE (hz (bad).has_value());
    }
    CHECK_FALSE (hz ("1234567890123456789012345678901234567890123456789").has_value());

    // Helpers for the piano display.
    CHECK (fab::noteFrequency (69) == Approx (440.0));
    CHECK (fab::noteFrequency (60) == Approx (261.6256).margin (0.001));
    int cents = 99;
    CHECK (fab::noteNameForFrequency (440.0, &cents) == "A4");
    CHECK (cents == 0);
    CHECK (fab::noteNameForFrequency (261.63, &cents) == "C4");
    CHECK (std::abs (cents) <= 1);
    CHECK (fab::noteNameForFrequency (448.0, &cents) == "A4");
    CHECK (cents > 25);
    CHECK (cents < 37);
    CHECK (fab::noteNameForFrequency (0.0).empty());
}

namespace
{
    /** Linear-bin spectra, 0 .. sr/2 inclusive. */
    struct MatchSpectra
    {
        std::vector<float> input, ref;
        int bins = 1025;
        double sr = 48000.0;
    };

    MatchSpectra makeMatch (double bumpDb, double bumpHz, double lowDb)
    {
        MatchSpectra m;
        m.input.assign (static_cast<size_t> (m.bins), -40.0f);
        m.ref = m.input;
        for (int k = 1; k < m.bins; ++k)
        {
            const double f = k * m.sr / (2.0 * (m.bins - 1));
            const double oct = std::log2 (f / bumpHz);
            double d = bumpDb * std::exp (-0.5 * oct * oct / (0.45 * 0.45));
            if (f < 150.0)
                d += lowDb;
            m.ref[static_cast<size_t> (k)] += static_cast<float> (d);
        }
        return m;
    }

    double matchError (const Effect& fx, const MatchSpectra& m, double sr)
    {
        // Compare (ref - input) with the EQ curve on a log grid, ignoring the overall level.
        std::vector<double> diff, curve;
        for (int i = 0; i < 64; ++i)
        {
            const double f = 60.0 * std::pow (12000.0 / 60.0, i / 63.0);
            const double pos = f / (m.sr / (2.0 * (m.bins - 1)));
            const int k = std::clamp (static_cast<int> (std::lround (pos)), 0, m.bins - 1);
            diff.push_back (static_cast<double> (m.ref[static_cast<size_t> (k)] - m.input[static_cast<size_t> (k)]));
            curve.push_back (fab::evaluateMagnitudeDb (fx, f, sr));
        }
        double meanD = 0.0, meanC = 0.0;
        for (size_t i = 0; i < diff.size(); ++i) { meanD += diff[i]; meanC += curve[i]; }
        meanD /= static_cast<double> (diff.size());
        meanC /= static_cast<double> (diff.size());
        double acc = 0.0;
        for (size_t i = 0; i < diff.size(); ++i)
        {
            const double e = (diff[i] - meanD) - (curve[i] - meanC);
            acc += e * e;
        }
        return std::sqrt (acc / static_cast<double> (diff.size()));
    }
}

TEST_CASE ("Mr Fab-pi EQ Match fits finite bands that reduce the spectral error", "[dsp][mrFabPi][fabpi]")
{
    const auto m = makeMatch (9.0, 3000.0, 5.0);
    const auto bands = fab::computeEqMatchBands (m.input.data(), m.ref.data(), m.bins, m.sr, 6);
    REQUIRE_FALSE (bands.empty());
    CHECK (bands.size() <= 6);
    bool nearBump = false;
    for (const auto& b : bands)
    {
        CHECK (std::isfinite (b.freqHz));
        CHECK (std::isfinite (b.gainDb));
        CHECK (std::isfinite (b.q));
        CHECK (b.freqHz >= 10.0);
        CHECK (b.freqHz <= 30000.0);
        CHECK (std::abs (b.gainDb) <= 30.0);
        CHECK (b.q >= 0.025);
        CHECK (b.q <= 40.0);
        CHECK ((b.shape == fab::Shape::bell || b.shape == fab::Shape::lowShelf || b.shape == fab::Shape::highShelf));
        if (std::abs (std::log2 (b.freqHz / 3000.0)) < 1.0 && b.gainDb > 3.0)
            nearBump = true;
    }
    CHECK (nearBump);

    auto fx = makeFx (m.sr, 0);
    const double before = matchError (*fx, m, m.sr);
    const int written = fab::applyMatchBands (*fx, bands);
    CHECK (written == static_cast<int> (bands.size()));
    const double after = matchError (*fx, m, m.sr);
    INFO ("error before " << before << " dB rms, after " << after << " dB rms");
    CHECK (before > 1.5);
    CHECK (after < 0.6 * before);
    for (int b = 0; b < written; ++b)
        CHECK (fx->param (fab::bandParam (b, fab::bEnabled)) == 1.0f);
    CHECK (fx->param (fab::bandParam (written, fab::bEnabled)) == 0.0f);

    // Occupied bands are skipped.
    auto busy = makeFx (m.sr, 0);
    setBand (*busy, 0, bell (700.0f, 2.0f));
    const int again = fab::applyMatchBands (*busy, bands);
    CHECK (again == static_cast<int> (bands.size()));
    CHECK (busy->param (fab::bandParam (0, fab::bFreq)) == Approx (700.0f));
    CHECK (busy->param (fab::bandParam (0, fab::bGain)) == Approx (2.0f));

    // Identical spectra need nothing; broken input is rejected without crashing.
    CHECK (fab::computeEqMatchBands (m.input.data(), m.input.data(), m.bins, m.sr, 6).empty());
    CHECK (fab::computeEqMatchBands (nullptr, m.ref.data(), m.bins, m.sr, 6).empty());
    CHECK (fab::computeEqMatchBands (m.input.data(), m.ref.data(), 2, m.sr, 6).empty());
    CHECK (fab::computeEqMatchBands (m.input.data(), m.ref.data(), m.bins, 0.0, 6).empty());
    CHECK (fab::computeEqMatchBands (m.input.data(), m.ref.data(), m.bins, m.sr, 0).empty());
    auto nan = m;
    nan.ref[100] = std::numeric_limits<float>::quiet_NaN();
    nan.ref[200] = std::numeric_limits<float>::infinity();
    for (const auto& b : fab::computeEqMatchBands (nan.input.data(), nan.ref.data(), nan.bins, nan.sr, 6))
    {
        CHECK (std::isfinite (b.freqHz));
        CHECK (std::isfinite (b.gainDb));
        CHECK (std::isfinite (b.q));
    }

    // The log-spaced analyzer version agrees about where the problem is.
    std::array<float, fab::spectrumPoints> a {}, r {};
    for (int i = 0; i < fab::spectrumPoints; ++i)
    {
        const double f = fab::pointFrequency (i);
        const double oct = std::log2 (f / 2000.0);
        a[static_cast<size_t> (i)] = -50.0f;
        r[static_cast<size_t> (i)] = -50.0f + static_cast<float> (-8.0 * std::exp (-0.5 * oct * oct / (0.4 * 0.4)));
    }
    const auto logBands = fab::computeEqMatchBandsLog (a.data(), r.data(), fab::spectrumPoints, 4);
    REQUIRE_FALSE (logBands.empty());
    CHECK (logBands.front().gainDb < -3.0);
    CHECK (std::abs (std::log2 (logBands.front().freqHz / 2000.0)) < 0.7);
}

TEST_CASE ("Mr Fab-pi saveState and loadState round-trip and ignore malformed input", "[dsp][mrFabPi][fabpi]")
{
    auto fx = makeFx (48000.0, 1);
    CHECK (fx->saveState().size() < 200);   // nothing special to keep yet: empty or a tiny header

    std::array<float, fab::spectrumPoints> ref {};
    for (int i = 0; i < fab::spectrumPoints; ++i)
        ref[static_cast<size_t> (i)] = -60.0f + 20.0f * std::sin (0.07f * static_cast<float> (i));
    fab::setReferenceSpectrum (*fx, ref.data(), fab::spectrumPoints);
    fab::setMidiLearnState (*fx, "cc74=b01_freq;cc75=b01_gain;note36=active");
    fab::setInstanceLabel (*fx, "Master EQ");

    const auto state = fx->saveState();
    REQUIRE_FALSE (state.empty());
    CHECK (state.size() <= 64u * 1024u);   // song files keep at most 64 KB of printable ASCII per effect
    for (const unsigned char c : state)
        CHECK ((c >= 0x20 && c <= 0x7E));

    auto other = makeFx (48000.0, 1);
    std::array<float, fab::spectrumPoints> none {};
    CHECK_FALSE (fab::getReferenceSpectrum (*other, none.data(), fab::spectrumPoints));
    CHECK (fab::midiLearnState (*other).empty());
    other->loadState (state);
    std::array<float, fab::spectrumPoints> got {};
    REQUIRE (fab::getReferenceSpectrum (*other, got.data(), fab::spectrumPoints));
    for (int i = 0; i < fab::spectrumPoints; ++i)
        CHECK (got[static_cast<size_t> (i)] == Approx (ref[static_cast<size_t> (i)]).margin (0.1));
    CHECK (fab::midiLearnState (*other) == "cc74=b01_freq;cc75=b01_gain;note36=active");
    CHECK (other->saveState() == state);   // stable: saving what was loaded gives the same text

    // Malformed input is ignored and leaves a fresh effect untouched.
    const std::vector<std::string> junk {
        "", "x", "{", "}{", "null", "[]", "{\"v\":", "garbage garbage garbage", std::string (70000, 'A'),
        "mrFabPi:1:ZZZZ", "\x01\x02\x03", std::string (4096, '{'), "{\"ref\":[1,2,3],\"midi\":12}", "{\"ref\":\"nan\"}" };
    for (const auto& j : junk)
    {
        auto f = makeFx (48000.0, 1);
        f->loadState (j);
        std::array<float, fab::spectrumPoints> g {};
        const bool has = fab::getReferenceSpectrum (*f, g.data(), fab::spectrumPoints);
        if (has)
            for (const float v : g)
                CHECK (std::isfinite (v));
        // The effect still processes cleanly after bad state.
        setBand (*f, 0, bell (1000.0f, 3.0f));
        auto l = noise (2048, 5u, 0.3), r = l;
        run (*f, l, r);
        CHECK (allFinite (l));
        CHECK (allFinite (r));
        const auto saved = f->saveState();
        for (const unsigned char c : saved)
            CHECK ((c >= 0x20 && c <= 0x7E));
    }

    // Parameters are not part of the state: loading never changes them.
    auto p = makeFx (48000.0, 2);
    setBand (*p, 3, bell (4321.0f, 5.0f));
    p->loadState (state);
    CHECK (p->param (fab::processingModeIndex) == 2.0f);
    CHECK (p->param (fab::bandParam (3, fab::bFreq)) == Approx (4321.0f));
}

TEST_CASE ("Mr Fab-pi instance registry and collision map", "[dsp][mrFabPi][fabpi]")
{
    auto a = makeFx (48000.0, 0);
    auto b = makeFx (48000.0, 0);
    setBand (*a, 0, bell (1000.0f, 3.0f));
    fab::setInstanceLabel (*a, "Vocal EQ");
    fab::setInstanceLabel (*b, "Bass EQ");
    auto l = noise (4096, 9u, 0.2), r = l;
    run (*a, l, r);
    run (*b, l, r);
    const auto ida = fab::instanceId (*a), idb = fab::instanceId (*b);
    CHECK (ida != 0);
    CHECK (idb != 0);
    CHECK (ida != idb);

    auto find = [] (std::uint64_t id) -> std::optional<fab::InstanceInfo>
    {
        for (const auto& i : fab::instances())
            if (i.id == id)
                return i;
        return std::nullopt;
    };
    const auto infoA = find (ida);
    REQUIRE (infoA.has_value());
    CHECK (infoA->label == "Vocal EQ");
    CHECK (infoA->bandsInUse == 1);
    CHECK (infoA->active);
    CHECK (infoA->curveDb[static_cast<size_t> (fab::spectrumPoints / 2)] != 0.0f);
    REQUIRE (find (idb).has_value());
    CHECK (find (idb)->bandsInUse == 0);

    b.reset();
    CHECK_FALSE (find (idb).has_value());
    CHECK (find (ida).has_value());

    // Collisions are high where both spectra are loud and close, zero otherwise.
    std::array<float, 4> x { -30.0f, -30.0f, -100.0f, -30.0f };
    std::array<float, 4> y { -30.0f, -60.0f, -100.0f, -31.0f };
    std::array<float, 4> out {};
    fab::computeCollisions (x.data(), y.data(), 4, out.data());
    CHECK (out[0] > 0.7f);
    CHECK (out[1] == 0.0f);
    CHECK (out[2] == 0.0f);
    CHECK (out[3] > 0.5f);
    for (const float v : out)
    {
        CHECK (v >= 0.0f);
        CHECK (v <= 1.0f);
    }
    fab::computeCollisions (nullptr, y.data(), 4, out.data());   // no crash
    fab::computeCollisions (x.data(), y.data(), 4, nullptr);
}

TEST_CASE ("Mr Fab-pi renders identically at every block size", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    const auto in = noise (24000, 91u, 0.3);
    for (const int mode : { 0, 1, 2 })
    {
        auto make = [&] ()
        {
            auto fx = makeFx (sr, mode, 1024);
            if (mode == 2)
                fx->setParam (fab::linearResolutionIndex, 0.0f);
            setBand (*fx, 0, bell (800.0f, 5.0f, 1.2f));
            BandSetup ls; ls.shape = fab::Shape::lowShelf; ls.freq = 120.0f; ls.gain = -3.0f;
            setBand (*fx, 1, ls);
            BandSetup hc; hc.shape = fab::Shape::highCut; hc.freq = 12000.0f; hc.slope = 36.0f;
            setBand (*fx, 2, hc);
            return fx;
        };
        auto reference = make();
        auto ref = in, refR = in;
        run (*reference, ref, refR, 512);
        REQUIRE (allFinite (ref));
        for (const int block : { 1, 13, 64, 256, 1024 })
        {
            if (mode == 2 && block == 1)
                continue;   // one sample at a time through the FFT engine is not interesting
            INFO ("mode " << mode << " block " << block);
            auto fx = make();
            auto l = in, r = in;
            run (*fx, l, r, block);
            REQUIRE (allFinite (l));
            CHECK (maxDiff (l, ref, 0, 0, in.size()) < 3.2e-5f);   // below -90 dBFS, from the very first sample
            CHECK (maxDiff (r, refR, 0, 0, in.size()) < 3.2e-5f);
        }
    }
}

TEST_CASE ("Mr Fab-pi holds its curve across sample rates and survives rate changes", "[dsp][mrFabPi][fabpi]")
{
    for (const double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
    {
        for (const int mode : { 0, 1 })
        {
            INFO ("sr " << sr << " mode " << mode);
            auto fx = makeFx (sr, mode);
            setBand (*fx, 0, bell (1000.0f, 6.0f, 1.0f));
            BandSetup lc; lc.shape = fab::Shape::lowCut; lc.freq = 80.0f; lc.slope = 24.0f;
            setBand (*fx, 1, lc);
            CHECK (fx->latencySamples() == (mode == 0 ? 0 : 16));
            for (const double f : { 40.0, 1000.0, 5000.0 })
            {
                const double expected = fab::evaluateMagnitudeDb (*fx, f, sr);
                CHECK (toneThrough (*fx, f, sr).db == Approx (expected).margin (0.3));
            }
        }
    }

    // prepare() again at another rate keeps working and reports the new Linear Phase latency.
    auto fx = makeFx (44100.0, 2);
    setBand (*fx, 0, bell (1000.0f, 6.0f));
    prime (*fx);
    CHECK (fx->latencySamples() == 5120);
    fx->prepare (96000.0, 256);
    prime (*fx);
    CHECK (fx->latencySamples() == fab::linearPhaseLatency (1, 96000.0));
    auto l = noise (20000, 93u, 0.3), r = l;
    run (*fx, l, r, 256);
    CHECK (allFinite (l));
    fx->prepare (48000.0, 4096);
    auto l2 = noise (20000, 94u, 0.3), r2 = l2;
    run (*fx, l2, r2, 4096);
    CHECK (allFinite (l2));
}

TEST_CASE ("Mr Fab-pi reset clears every tail and bad samples never poison the filters", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    for (const int mode : { 0, 1, 2 })
    {
        INFO ("mode " << mode);
        auto fx = makeFx (sr, mode);
        if (mode == 2)
            fx->setParam (fab::linearResolutionIndex, 0.0f);
        setBand (*fx, 0, bell (500.0f, 12.0f, 8.0f));
        setBand (*fx, 1, bell (3000.0f, -12.0f, 4.0f));
        setBandParam (*fx, 1, fab::bDynRange, -6.0f);
        fx->setParam (fab::characterModeIndex, 2.0f);
        auto loud = sine (24000, 500.0, 0.8, sr), loudR = loud;
        run (*fx, loud, loudR);
        fx->reset();
        std::vector<float> l (8192, 0.0f), r (8192, 0.0f);
        run (*fx, l, r);
        CHECK (peakOf (l) < 1.0e-6f);
        CHECK (peakOf (r) < 1.0e-6f);
    }

    for (const int mode : { 0, 1, 2 })
    {
        INFO ("mode " << mode);
        auto fx = makeFx (sr, mode);
        if (mode == 2)
            fx->setParam (fab::linearResolutionIndex, 0.0f);
        setBand (*fx, 0, bell (1000.0f, 6.0f));
        BandSetup hs; hs.shape = fab::Shape::highCut; hs.freq = 8000.0f; hs.slope = 48.0f;
        setBand (*fx, 1, hs);
        setBand (*fx, 2, bell (2500.0f, -6.0f, 2.0f));
        setBandParam (*fx, 2, fab::bDynRange, -6.0f);
        auto in = sine (48000, 1000.0, 0.25, sr);
        const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
        for (const size_t at : { size_t (10000), size_t (10001), size_t (20000) })
            in[at] = (at % 2 == 0) ? nan : inf;
        in[30000] = -inf;
        in[30001] = 1.0e30f;
        auto l = in, r = in;
        run (*fx, l, r, 256);
        CHECK (allFinite (l));
        CHECK (allFinite (r));
        // After the garbage the effect is back to its normal gain (one second of clean tone later).
        const size_t window = cycleWindow (1000.0, sr);
        auto again = sine (96000, 1000.0, 0.25, sr), againR = again;
        run (*fx, again, againR, 256);
        REQUIRE (allFinite (again));
        const size_t from = 96000 - window;
        const auto clean = sine (96000, 1000.0, 0.25, sr);
        const double db = toDb (std::abs (project (again, 1000.0, sr, from, window) / project (clean, 1000.0, sr, from, window)));
        // The same settings that never saw the garbage give the reference gain.
        auto reference = makeFx (sr, mode);
        if (mode == 2)
            reference->setParam (fab::linearResolutionIndex, 0.0f);
        setBand (*reference, 0, bell (1000.0f, 6.0f));
        BandSetup hc; hc.shape = fab::Shape::highCut; hc.freq = 8000.0f; hc.slope = 48.0f;
        setBand (*reference, 1, hc);
        setBand (*reference, 2, bell (2500.0f, -6.0f, 2.0f));
        setBandParam (*reference, 2, fab::bDynRange, -6.0f);
        auto refSig = clean, refSigR = clean;
        run (*reference, refSig, refSigR, 256);
        const double refDb = toDb (std::abs (project (refSig, 1000.0, sr, from, window) / project (clean, 1000.0, sr, from, window)));
        INFO ("after garbage " << db << " dB, reference " << refDb << " dB");
        CHECK (db == Approx (refDb).margin (0.1));
    }

    // Hostile parameter values (out of range, NaN) are clamped or ignored and the output stays finite.
    auto fx = makeFx (sr, 1);
    for (int i = 0; i < fab::paramCount; ++i)
    {
        const float v = (i % 3 == 0) ? 1.0e9f : (i % 3 == 1 ? -1.0e9f : std::numeric_limits<float>::quiet_NaN());
        fx->setParam (i, v);
    }
    auto l = noise (8192, 99u, 0.3), r = l;
    run (*fx, l, r, 512);
    CHECK (allFinite (l));
    CHECK (allFinite (r));
    for (int i = 0; i < fab::paramCount; ++i)
    {
        const auto& s = paramSpecs (EffectType::mrFabPi)[static_cast<size_t> (i)];
        CHECK (fx->param (i) >= s.min);
        CHECK (fx->param (i) <= s.max);
    }
}

// ---------------------------------------------------------------------------------------------
// T09: factory presets and CPU benchmark
// ---------------------------------------------------------------------------------------------

TEST_CASE ("Mr Fab-pi 24 factory presets render finite, unclipped, DC free audio", "[dsp][mrFabPi][fabpi]")
{
    constexpr double sr = 48000.0;
    const auto& bank = builtInPresets (EffectType::mrFabPi);
    REQUIRE (bank.size() == 24);
    std::map<std::string, int> groups;
    for (const auto& p : bank)
        ++groups[p.group];
    CHECK (groups["Default"] == 1);
    CHECK (groups["Mastering"] == 6);
    CHECK (groups["Vocals"] == 6);
    CHECK (groups["Drums"] == 4);
    CHECK (groups["Bass"] == 2);
    CHECK (groups["Guitars"] == 3);
    CHECK (groups["Keys"] == 2);
    CHECK (groups.size() == 7);

    const auto& specs = paramSpecs (EffectType::mrFabPi);
    for (const auto& preset : bank)
    {
        INFO ("preset " << preset.id << " (" << preset.name << ")");
        auto fx = createEffect (EffectType::mrFabPi);
        fx->prepare (sr, 512);
        const auto values = valuesFor (EffectType::mrFabPi, preset);
        REQUIRE (values.size() == specs.size());
        for (size_t i = 0; i < values.size(); ++i)
            fx->setParam (static_cast<int> (i), values[i]);
        prime (*fx);
        const int lat = fx->latencySamples();
        CHECK (lat >= 0);

        // -12 dBFS peak: three sines at 100 Hz, 1 kHz and 5 kHz.
        const size_t total = 96000 + static_cast<size_t> (lat) + 16384;
        auto in = sine (total, 100.0, 0.25 / 3.0, sr);
        in = mix (in, sine (total, 1000.0, 0.25 / 3.0, sr));
        in = mix (in, sine (total, 5000.0, 0.25 / 3.0, sr));
        auto l = in, r = in;
        run (*fx, l, r, 512);
        REQUIRE (allFinite (l));
        REQUIRE (allFinite (r));
        CHECK (peakOf (l) <= 1.0f);
        CHECK (peakOf (r) <= 1.0f);
        CHECK (peakOf (l) > 0.01f);   // really passes audio

        // DC over exactly one second (a whole number of cycles of every tone).
        double dcL = 0.0, dcR = 0.0;
        for (size_t i = total - 48000; i < total; ++i)
        {
            dcL += static_cast<double> (l[i]);
            dcR += static_cast<double> (r[i]);
        }
        CHECK (std::abs (dcL / 48000.0) < 3.16e-5);
        CHECK (std::abs (dcR / 48000.0) < 3.16e-5);

        const auto tel = fab::readTelemetry (*fx);
        CHECK (tel.latencySamples == lat);
        CHECK (std::isfinite (tel.peakL));
        CHECK (std::isfinite (tel.rmsL));
        for (const float v : tel.postSpectrumDb)
            CHECK (std::isfinite (v));
        for (const float v : tel.bandDynGainDb)
            CHECK (std::isfinite (v));

        // The preset's curve is finite everywhere and inside the +/-36 dB the output stage can undo.
        for (const double f : { 20.0, 100.0, 1000.0, 10000.0, 20000.0 })
        {
            const double db = fab::evaluateMagnitudeDb (*fx, f, sr);
            CHECK (std::isfinite (db));
            CHECK (std::abs (db) < 60.0);
        }
    }

    // Init - Default is transparent: no bands, bit-exact (aligned) pass-through.
    const auto* init = findBuiltInPreset ("mrFabPiInitDefault");
    REQUIRE (init != nullptr);
    auto fx = createEffect (EffectType::mrFabPi);
    fx->prepare (sr, 512);
    const auto values = valuesFor (EffectType::mrFabPi, *init);
    for (size_t i = 0; i < values.size(); ++i)
        fx->setParam (static_cast<int> (i), values[i]);
    prime (*fx);
    const size_t lat = static_cast<size_t> (fx->latencySamples());
    const auto in = noise (24000, 101u, 0.4);
    auto l = in, r = in;
    run (*fx, l, r);
    CHECK (maxDiff (l, in, lat, 0, in.size() - lat) < kNullLinear);
}

TEST_CASE ("Mr Fab-pi CPU benchmark", "[.perf][fabpi-perf]")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    const size_t seconds = 20;
    const size_t total = static_cast<size_t> (sr) * seconds;
    const auto in = noise (total, 103u, 0.25);

    struct Scenario { const char* name; int mode; bool spectral; };
    const Scenario scenarios[] {
        { "Zero Latency, 12 bands", 0, false },
        { "Natural Phase, 12 bands", 1, false },
        { "Linear Phase Medium, 12 bands", 2, false },
        { "Natural Phase, 12 bands + 2 Spectral Dynamics bands", 1, true } };

    for (const auto& s : scenarios)
    {
        auto fx = makeFx (sr, s.mode, block);
        fx->setParam (fab::linearResolutionIndex, 1.0f);
        for (int b = 0; b < 12; ++b)
        {
            BandSetup bs = bell (60.0f * std::pow (1.5f, static_cast<float> (b)), (b % 2 == 0) ? 3.0f : -2.0f, 1.2f);
            if (b == 0) { bs.shape = fab::Shape::lowCut; bs.freq = 30.0f; bs.slope = 24.0f; }
            if (b == 11) { bs.shape = fab::Shape::highShelf; bs.freq = 9000.0f; bs.gain = 2.0f; }
            setBand (*fx, b, bs);
            if (b >= 4 && b < 6)
            {
                setBandParam (*fx, b, fab::bDynRange, -4.0f);
                setBandParam (*fx, b, fab::bDynThresh, -30.0f);
            }
        }
        if (s.spectral)
            for (const int b : { 6, 7 })
            {
                setBandParam (*fx, b, fab::bDynRange, -6.0f);
                setBandParam (*fx, b, fab::bDynThresh, -35.0f);
                setBandParam (*fx, b, fab::bSpectral, 1.0f);
            }
        auto l = in, r = in;
        // Warm-up so allocation and table builds are not measured.
        run (*fx, l, r, block);
        l = in; r = in;
        const auto t0 = std::chrono::steady_clock::now();
        run (*fx, l, r, block);
        const auto t1 = std::chrono::steady_clock::now();
        const double wall = std::chrono::duration<double> (t1 - t0).count();
        const double cpuPercent = 100.0 * wall / static_cast<double> (seconds);
        std::printf ("[fabpi-perf] %-60s %6.2f %% CPU of one core at 48 kHz stereo, block %d\n", s.name, cpuPercent, block);
        INFO (s.name << ": " << cpuPercent << " % CPU");
        REQUIRE (allFinite (l));
        CHECK (cpuPercent < 100.0);
    }
}
