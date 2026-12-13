#include <ms/dsp/Spectrum.h>
#include <ms/dsp/StudioEq.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <set>
#include <string>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    std::vector<float> defaults()
    {
        std::vector<float> v;
        for (const auto& s : studioEq::specs())
            v.push_back (s.defaultValue);
        return v;
    }

    float sineGainDb (Effect& fx, double freq, double sr = 48000.0)
    {
        constexpr int n = 48000;
        std::vector<float> l (n), r (n);
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = static_cast<float> (0.25 * std::sin (2.0 * std::numbers::pi * freq * i / sr));
        fx.process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        double peak = 0.0;
        for (int i = n / 2; i < n; ++i)
            peak = std::max (peak, static_cast<double> (std::fabs (l[static_cast<size_t> (i)])));
        return static_cast<float> (20.0 * std::log10 (peak / 0.25));
    }
}

TEST_CASE ("Studio EQ parameters: layout, ids and ranges", "[dsp][studioEq]")
{
    const auto& specs = studioEq::specs();
    REQUIRE (specs.size() == 29);
    REQUIRE (static_cast<int> (specs.size()) <= maxParams);
    std::set<std::string> ids;
    for (const auto& s : specs)
        ids.insert (s.id);
    CHECK (ids.size() == specs.size());
    CHECK (std::string (specs[static_cast<size_t> (studioEq::freqIndex (0))].id) == "f1");
    CHECK (std::string (specs[static_cast<size_t> (studioEq::gainIndex (6))].id) == "g7");
    CHECK (std::string (specs[static_cast<size_t> (studioEq::qIndex (3))].id) == "q4");
    CHECK (studioEq::qIndex (0) == -1);
    CHECK (studioEq::qIndex (6) == -1);
    CHECK (effectTypeFromString ("studioEq") == EffectType::studioEq);
    CHECK (paramIndex (EffectType::studioEq, "g4") == studioEq::gainIndex (3));
    CHECK (paramIndex (EffectType::studioEq, "dynFreq") == studioEq::dynFreqIndex);
    CHECK (paramIndex (EffectType::studioEq, "dynRelease") == studioEq::dynReleaseIndex);
    CHECK (specs[static_cast<size_t> (studioEq::dynRangeIndex)].defaultValue == 0.0f);   // off in old songs
}

TEST_CASE ("Studio EQ response follows its settings", "[dsp][studioEq]")
{
    auto s = studioEq::Settings::fromValues (defaults());
    for (const double f : { 30.0, 200.0, 1000.0, 8000.0, 16000.0 })
        CHECK (studioEq::responseDb (s, f) == Approx (0.0f).margin (0.01f));

    s.gain[3] = 6.0f;   // bell at 1 kHz
    CHECK (studioEq::responseDb (s, 1000.0) == Approx (6.0f).margin (0.05f));
    CHECK (std::abs (studioEq::responseDb (s, 100.0)) < 0.3f);

    s = studioEq::Settings::fromValues (defaults());
    s.lowCut = 100.0f;
    CHECK (studioEq::responseDb (s, 100.0) == Approx (-3.0f).margin (0.1f));
    CHECK (studioEq::responseDb (s, 25.0) < -20.0f);              // two octaves down, 12 dB per octave
    s.steep = true;
    CHECK (studioEq::responseDb (s, 100.0) == Approx (-3.0f).margin (0.1f));
    CHECK (studioEq::responseDb (s, 25.0) < -44.0f);              // 24 dB per octave
    CHECK (studioEq::responseDb (s, 2000.0) == Approx (0.0f).margin (0.05f));

    s = studioEq::Settings::fromValues (defaults());
    s.gain[6] = -4.0f;    // high shelf at 10 kHz
    CHECK (studioEq::responseDb (s, 19000.0) == Approx (-4.0f).margin (0.5f));
    s.outputDb = 2.0f;
    CHECK (studioEq::responseDb (s, 200.0) == Approx (2.0f).margin (0.05f));
}

TEST_CASE ("Studio EQ processes audio as its response says", "[dsp][studioEq]")
{
    auto fx = createEffect (EffectType::studioEq);
    fx->prepare (48000.0, 512);
    CHECK (std::abs (sineGainDb (*fx, 1000.0)) < 0.05f);   // flat by default

    fx->setParam (studioEq::gainIndex (3), 6.0f);
    fx->reset();
    CHECK (sineGainDb (*fx, 1000.0) == Approx (6.0f).margin (0.1f));

    fx->setParam (studioEq::gainIndex (3), 0.0f);
    fx->setParam (studioEq::lowCutIndex, 200.0f);
    fx->reset();
    CHECK (sineGainDb (*fx, 50.0) < -20.0f);
    fx->setParam (studioEq::freqIndex (6), 50.0f);   // below its range: clamped to 1 kHz
    CHECK (fx->param (studioEq::freqIndex (6)) == Approx (1000.0f));
}

TEST_CASE ("Spectrum finds a sine at its frequency and level", "[dsp][spectrum]")
{
    constexpr double sr = 48000.0;
    std::vector<float> mono (spectrum::fftSize);
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = static_cast<float> (0.5 * std::sin (2.0 * std::numbers::pi * 1000.0 * static_cast<double> (i) / sr));
    const auto bins = spectrum::binLevels (mono);
    REQUIRE (bins.size() == spectrum::fftSize / 2 + 1);
    size_t loudest = 0;
    for (size_t k = 1; k < bins.size(); ++k)
        if (bins[k] > bins[loudest])
            loudest = k;
    CHECK (static_cast<double> (loudest) * sr / spectrum::fftSize == Approx (1000.0).margin (12.0));
    CHECK (bins[loudest] == Approx (-6.0f).margin (1.6f));   // half scale, within the window's scalloping

    const auto points = spectrum::logLevels (bins, sr, 200);
    REQUIRE (points.size() == 200);
    int best = 0;
    for (int i = 1; i < 200; ++i)
        if (points[static_cast<size_t> (i)] > points[static_cast<size_t> (best)])
            best = i;
    CHECK (spectrum::pointFrequency (best, 200) == Approx (1000.0).epsilon (0.08));
    CHECK (points[10] < -60.0f);   // nothing near 25 Hz

    CHECK (spectrum::binLevels ({}).front() < -100.0f);   // silence, no crash
}

TEST_CASE ("Studio EQ dynamic band moves only while its range is loud", "[dsp][studioEq]")
{
    auto settings = studioEq::Settings::fromValues (defaults());
    CHECK_FALSE (settings.dynamicOn());
    settings.dynFreq = 3000.0f;
    settings.dynThreshold = -30.0f;
    settings.dynRange = -9.0f;
    CHECK (studioEq::dynamicGainFor (settings, -40.0f) == 0.0f);
    CHECK (studioEq::dynamicGainFor (settings, -24.0f) == Approx (-3.0f));
    CHECK (studioEq::dynamicGainFor (settings, 0.0f) == Approx (-9.0f));   // never past the range
    settings.dynRange = 6.0f;
    CHECK (studioEq::dynamicGainFor (settings, -10.0f) == Approx (6.0f));  // lifts when positive
    CHECK (studioEq::responseDb (settings, 3000.0, 48000.0, 6.0f) == Approx (6.0f).margin (0.05f));
    CHECK (studioEq::responseDb (settings, 3000.0) == Approx (0.0f).margin (0.01f));   // at rest

    auto make = [] (float threshold)
    {
        auto fx = studioEq::create();
        fx->prepare (48000.0, 512);
        fx->setParam (studioEq::dynFreqIndex, 3000.0f);
        fx->setParam (studioEq::dynQIndex, 2.0f);
        fx->setParam (studioEq::dynThresholdIndex, threshold);
        fx->setParam (studioEq::dynRangeIndex, -9.0f);
        return fx;
    };
    // A loud 3 kHz tone (-12 dBFS) is dipped; the same tone below the threshold passes untouched.
    auto loud = make (-40.0f);
    CHECK (sineGainDb (*loud, 3000.0) == Approx (-9.0f).margin (0.6f));
    CHECK (loud->gainReductionDb() == Approx (-9.0f).margin (0.1f));
    auto quiet = make (-6.0f);
    CHECK (sineGainDb (*quiet, 3000.0) == Approx (0.0f).margin (0.1f));
    // A loud tone far from the band does not trigger it.
    auto far = make (-40.0f);
    CHECK (sineGainDb (*far, 200.0) == Approx (0.0f).margin (0.5f));
}
