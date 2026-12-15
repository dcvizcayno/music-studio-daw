#include <ms/dsp/Spectrum.h>
#include <ms/dsp/StudioEq.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <numbers>
#include <set>
#include <string>
#include <thread>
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
    REQUIRE (specs.size() == 98);
    CHECK (std::string (specs[static_cast<size_t> (studioEq::freeTimingIndex (0))].id) == "b1Timing");
    CHECK (std::string (specs[static_cast<size_t> (studioEq::linearPhaseIndex)].id) == "linearPhase");
    CHECK (specs[static_cast<size_t> (studioEq::linearPhaseIndex)].defaultValue == 0.0f);   // off in old songs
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

namespace
{
    std::vector<float> withFree (int band, studioEq::Shape shape, float freq, float gain, float q = 1.0f, int slope = 0,
                                 studioEq::Place place = studioEq::Place::stereo)
    {
        auto v = defaults();
        v[static_cast<size_t> (studioEq::freeShapeIndex (band))] = static_cast<float> (shape);
        v[static_cast<size_t> (studioEq::freeFreqIndex (band))] = freq;
        v[static_cast<size_t> (studioEq::freeGainIndex (band))] = gain;
        v[static_cast<size_t> (studioEq::freeQIndex (band))] = q;
        v[static_cast<size_t> (studioEq::freeSlopeIndex (band))] = static_cast<float> (slope);
        v[static_cast<size_t> (studioEq::freePlaceIndex (band))] = static_cast<float> (place);
        return v;
    }

    std::unique_ptr<Effect> eqWith (const std::vector<float>& values)
    {
        auto fx = studioEq::create();
        fx->prepare (48000.0, 512);
        for (size_t i = 0; i < values.size(); ++i)
            fx->setParam (static_cast<int> (i), values[i]);
        return fx;
    }

    /** Peak level in dB (relative to 0.25) of each side after a 1 kHz tone, left and right given as signs. */
    std::pair<float, float> sidesDb (Effect& fx, float leftSign, float rightSign, double freq = 1000.0)
    {
        constexpr int n = 48000;
        std::vector<float> l (n), r (n);
        for (int i = 0; i < n; ++i)
        {
            const auto x = static_cast<float> (0.25 * std::sin (2.0 * std::numbers::pi * freq * i / 48000.0));
            l[static_cast<size_t> (i)] = leftSign * x;
            r[static_cast<size_t> (i)] = rightSign * x;
        }
        fx.process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        double pl = 0.0, pr = 0.0;
        for (int i = n / 2; i < n; ++i)
        {
            pl = std::max (pl, static_cast<double> (std::fabs (l[static_cast<size_t> (i)])));
            pr = std::max (pr, static_cast<double> (std::fabs (r[static_cast<size_t> (i)])));
        }
        auto db = [] (double p) { return static_cast<float> (20.0 * std::log10 (std::max (p, 1.0e-9) / 0.25)); };
        return { db (pl), db (pr) };
    }
}

TEST_CASE ("Studio EQ free bands: off by default, shapes and slopes (ADR-0107)", "[dsp][studioEq]")
{
    using studioEq::Shape;
    const auto& specs = studioEq::specs();
    CHECK (std::string (specs[static_cast<size_t> (studioEq::freeShapeIndex (0))].id) == "b1Shape");
    CHECK (std::string (specs[static_cast<size_t> (studioEq::freePlaceIndex (7))].id) == "b8Place");
    CHECK (std::string (specs[static_cast<size_t> (studioEq::amountIndex)].id) == "amount");
    CHECK (std::string (specs[static_cast<size_t> (studioEq::hearChangeIndex)].id) == "hearChange");
    CHECK (choiceCount (specs[static_cast<size_t> (studioEq::freeShapeIndex (2))]) == 7);

    auto bell = studioEq::Settings::fromValues (withFree (0, Shape::bell, 1000.0f, -6.0f, 2.0f));
    CHECK (studioEq::responseDb (bell, 1000.0) == Approx (-6.0f).margin (0.05f));
    CHECK (studioEq::freeBandResponseDb (bell, 0, 1000.0) == Approx (-6.0f).margin (0.05f));
    CHECK (std::abs (studioEq::responseDb (bell, 100.0)) < 0.2f);
    // A bell with no gain is off.
    CHECK (studioEq::responseDb (studioEq::Settings::fromValues (withFree (0, Shape::bell, 1000.0f, 0.0f)), 1000.0) == Approx (0.0f).margin (0.01f));

    for (int slope = 0; slope < 3; ++slope)
    {
        const auto cut = studioEq::Settings::fromValues (withFree (1, Shape::lowCut, 200.0f, 0.0f, 1.0f, slope));
        CHECK (studioEq::responseDb (cut, 200.0) == Approx (-3.0f).margin (0.1f));
        // One octave down: about 12, 24 or 48 dB lower than at the corner.
        const auto drop = studioEq::responseDb (cut, 200.0) - studioEq::responseDb (cut, 100.0);
        CHECK (drop == Approx (static_cast<float> (studioEq::cutSlopes[slope]) - 3.0f).margin (2.5f));
    }
    const auto high = studioEq::Settings::fromValues (withFree (2, Shape::highCut, 5000.0f, 0.0f, 1.0f, 1));
    CHECK (studioEq::responseDb (high, 20000.0) < -40.0f);
    CHECK (std::abs (studioEq::responseDb (high, 500.0)) < 0.1f);

    const auto notch = studioEq::Settings::fromValues (withFree (3, Shape::notch, 3000.0f, 0.0f, 8.0f));
    CHECK (studioEq::responseDb (notch, 3000.0) < -40.0f);
    CHECK (std::abs (studioEq::responseDb (notch, 1500.0)) < 0.3f);

    const auto shelf = studioEq::Settings::fromValues (withFree (4, Shape::highShelf, 8000.0f, 4.0f));
    CHECK (studioEq::responseDb (shelf, 18000.0) == Approx (4.0f).margin (0.5f));

    // The processor matches the drawn curve.
    auto fx = eqWith (withFree (0, Shape::bell, 1000.0f, -6.0f, 2.0f));
    CHECK (sineGainDb (*fx, 1000.0) == Approx (-6.0f).margin (0.2f));
}

TEST_CASE ("Studio EQ free bands can work on the middle or the sides only (ADR-0107)", "[dsp][studioEq]")
{
    using studioEq::Shape;
    using studioEq::Place;
    // A -12 dB bell on the middle: a centred tone (same on both sides) drops, a side-only tone does not.
    {
        auto fx = eqWith (withFree (0, Shape::bell, 1000.0f, -12.0f, 1.0f, 0, Place::mid));
        const auto [l, r] = sidesDb (*fx, 1.0f, 1.0f);
        CHECK (l == Approx (-12.0f).margin (0.3f));
        CHECK (r == Approx (-12.0f).margin (0.3f));
    }
    {
        auto fx = eqWith (withFree (0, Shape::bell, 1000.0f, -12.0f, 1.0f, 0, Place::mid));
        const auto [l, r] = sidesDb (*fx, 1.0f, -1.0f);
        CHECK (l == Approx (0.0f).margin (0.2f));
        CHECK (r == Approx (0.0f).margin (0.2f));
    }
    // On the sides it is the other way round.
    {
        auto fx = eqWith (withFree (0, Shape::bell, 1000.0f, -12.0f, 1.0f, 0, Place::side));
        CHECK (sidesDb (*fx, 1.0f, 1.0f).first == Approx (0.0f).margin (0.2f));
    }
    {
        auto fx = eqWith (withFree (0, Shape::bell, 1000.0f, -12.0f, 1.0f, 0, Place::side));
        CHECK (sidesDb (*fx, 1.0f, -1.0f).first == Approx (-12.0f).margin (0.3f));
    }
}

TEST_CASE ("Studio EQ Amount, Match level and Hear the change (ADR-0107)", "[dsp][studioEq]")
{
    using studioEq::Shape;
    auto values = withFree (0, Shape::bell, 1000.0f, 6.0f, 1.0f);
    values[static_cast<size_t> (studioEq::gainIndex (3))] = 3.0f;   // and an old band, at 1 kHz too
    values[static_cast<size_t> (studioEq::amountIndex)] = 50.0f;
    CHECK (studioEq::responseDb (studioEq::Settings::fromValues (values), 1000.0) == Approx (4.5f).margin (0.1f));
    values[static_cast<size_t> (studioEq::amountIndex)] = 200.0f;
    CHECK (studioEq::responseDb (studioEq::Settings::fromValues (values), 1000.0) == Approx (18.0f).margin (0.2f));
    values[static_cast<size_t> (studioEq::amountIndex)] = 0.0f;
    CHECK (studioEq::responseDb (studioEq::Settings::fromValues (values), 1000.0) == Approx (0.0f).margin (0.01f));

    // Match level: a broad boost comes back to about 0 dB on average.
    auto broad = withFree (0, Shape::bell, 1000.0f, 9.0f, 0.4f);
    auto s = studioEq::Settings::fromValues (broad);
    CHECK (studioEq::matchGainDb (s) < -3.0f);
    broad[static_cast<size_t> (studioEq::matchLevelIndex)] = 1.0f;
    s = studioEq::Settings::fromValues (broad);
    double sum = 0.0;
    int n = 0;
    for (double f = 50.0; f <= 10100.0; f *= std::pow (2.0, 1.0 / 3.0), ++n)
        sum += studioEq::responseDb (s, f);
    CHECK (sum / n == Approx (0.0).margin (0.05));

    // Hear the change: a flat EQ gives silence, a 6 dB bell gives what it added (about 0.25 x (2 - 1)).
    {
        auto flat = defaults();
        flat[static_cast<size_t> (studioEq::hearChangeIndex)] = 1.0f;
        auto fx = eqWith (flat);
        CHECK (sineGainDb (*fx, 1000.0) < -100.0f);
    }
    {
        auto bell = withFree (0, Shape::bell, 1000.0f, 6.0206f, 1.0f);
        bell[static_cast<size_t> (studioEq::hearChangeIndex)] = 1.0f;
        auto fx = eqWith (bell);
        CHECK (sineGainDb (*fx, 1000.0) == Approx (0.0f).margin (0.3f));   // 2x - x = x at the centre
    }
}

TEST_CASE ("Spectrum hot spots: a ring and a build-up stand out, a flat spectrum has none", "[studioEq][spectrum]")
{
    constexpr int points = 360;
    // Pink-like slope: -3 dB per octave from -30 dB at 20 Hz.
    std::vector<float> levels (points);
    for (int i = 0; i < points; ++i)
        levels[static_cast<size_t> (i)] = -30.0f - 3.0f * static_cast<float> (std::log2 (spectrum::pointFrequency (i, points) / 20.0));
    CHECK (spectrum::findHotSpots (levels).empty());

    auto pointFor = [] (double hz)
    {
        int best = 0;
        for (int i = 1; i < points; ++i)
            if (std::abs (std::log2 (spectrum::pointFrequency (i, points) / hz)) < std::abs (std::log2 (spectrum::pointFrequency (best, points) / hz)))
                best = i;
        return best;
    };
    auto withRing = levels;
    withRing[static_cast<size_t> (pointFor (650.0))] += 14.0f;   // one narrow spike
    auto spots = spectrum::findHotSpots (withRing);
    REQUIRE (spots.size() == 1);
    CHECK (spots[0].hz == Approx (650.0).epsilon (0.03));
    CHECK (spots[0].narrow);
    CHECK (spots[0].name == "Ring");
    CHECK (spots[0].excessDb > 10.0f);

    // A broad hump around 250 Hz is a build-up, not a ring; both come back, low to high.
    const auto centre = pointFor (250.0);
    for (int k = -30; k <= 30; ++k)
        withRing[static_cast<size_t> (centre + k)] += 13.0f * std::exp (-static_cast<float> (k * k) / 144.0f);
    spots = spectrum::findHotSpots (withRing);
    REQUIRE (spots.size() == 2);
    CHECK (spots[0].hz == Approx (250.0).epsilon (0.05));
    CHECK_FALSE (spots[0].narrow);
    CHECK (spots[0].name == "Build-up");
    CHECK (spots[1].name == "Ring");

    // At most maxCount, the strongest kept.
    CHECK (spectrum::findHotSpots (withRing, 1).size() == 1);
    CHECK (spectrum::findHotSpots (withRing, 1)[0].name == "Ring");
}

TEST_CASE ("Studio EQ linear phase: same curve, a symmetric impulse, the latency it reports", "[dsp][studioEq]")
{
    using studioEq::Shape;
    auto values = withFree (0, Shape::bell, 1000.0f, 6.0f, 1.0f);
    values[static_cast<size_t> (studioEq::freeFreqIndex (1))] = 80.0f;
    values[static_cast<size_t> (studioEq::freeShapeIndex (1))] = static_cast<float> (Shape::lowCut);
    values[static_cast<size_t> (studioEq::freeSlopeIndex (1))] = 1.0f;
    auto minimum = eqWith (values);
    CHECK (minimum->latencySamples() == 0);
    values[static_cast<size_t> (studioEq::linearPhaseIndex)] = 1.0f;
    auto linear = eqWith (values);
    CHECK (linear->latencySamples() == studioEq::linearPhaseLatency);
    const auto settings = studioEq::Settings::fromValues (values);
    for (const double hz : { 60.0, 300.0, 1000.0, 4000.0 })
    {
        CHECK (sineGainDb (*linear, hz) == Approx (studioEq::responseDb (settings, hz)).margin (0.5));
        linear->reset();
    }

    // An impulse comes out centred on the latency and mirrored around it.
    constexpr int n = studioEq::linearPhaseLatency * 2 + 512;
    std::vector<float> l (n, 0.0f), r (n, 0.0f);
    l[0] = r[0] = 1.0f;
    linear->reset();
    linear->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
    const auto peak = std::max_element (l.begin(), l.end(), [] (float a, float b) { return std::fabs (a) < std::fabs (b); }) - l.begin();
    CHECK (peak == studioEq::linearPhaseLatency);
    for (int k : { 1, 5, 40, 300 })
        CHECK (l[static_cast<size_t> (peak + k)] == Approx (l[static_cast<size_t> (peak - k)]).margin (1.0e-4));
    CHECK (r[static_cast<size_t> (peak)] == Approx (l[static_cast<size_t> (peak)]));

    // Hear the change still nulls: dry waits as long as the filter does.
    values[static_cast<size_t> (studioEq::hearChangeIndex)] = 1.0f;
    values[static_cast<size_t> (studioEq::freeGainIndex (0))] = 0.0f;
    values[static_cast<size_t> (studioEq::freeShapeIndex (1))] = 0.0f;
    auto flat = eqWith (values);
    CHECK (sineGainDb (*flat, 1000.0) < -40.0f);
}

TEST_CASE ("Studio EQ hits and tails: a band works on the attack or on what rings on", "[dsp][studioEq]")
{
    using studioEq::Shape;
    // A 200 Hz tone that starts after 0.5 s of silence and holds for 1.5 s.
    auto burstGains = [] (studioEq::Timing timing)
    {
        auto values = withFree (0, Shape::bell, 200.0f, 12.0f, 1.0f);
        values[static_cast<size_t> (studioEq::freeTimingIndex (0))] = static_cast<float> (timing);
        auto fx = eqWith (values);
        constexpr int n = 96000;
        std::vector<float> l (n, 0.0f), r (n, 0.0f), in (n, 0.0f);
        for (int i = 24000; i < n; ++i)
            in[static_cast<size_t> (i)] = static_cast<float> (0.1 * std::sin (2.0 * std::numbers::pi * 200.0 * i / 48000.0));
        l = r = in;
        for (int start = 0; start < n; start += 512)
            fx->process (l.data() + start, r.data() + start, std::min (512, n - start), nullptr, nullptr, 120.0);
        auto rmsDb = [&] (int from, int to)
        {
            double a = 0.0, b = 0.0;
            for (int i = from; i < to; ++i)
            {
                a += l[static_cast<size_t> (i)] * l[static_cast<size_t> (i)];
                b += in[static_cast<size_t> (i)] * in[static_cast<size_t> (i)];
            }
            return static_cast<float> (10.0 * std::log10 (a / b));
        };
        return std::pair { rmsDb (24000, 24000 + 480), rmsDb (72000, 96000) };   // the first 10 ms, and the held tone
    };
    const auto [hitAttack, hitTail] = burstGains (studioEq::Timing::hits);
    const auto [tailAttack, tailTail] = burstGains (studioEq::Timing::tails);
    const auto [allAttack, allTail] = burstGains (studioEq::Timing::always);
    CHECK (allTail == Approx (12.0f).margin (0.5f));
    CHECK (hitTail == Approx (0.0f).margin (0.5f));     // held: no boost
    CHECK (hitAttack > 3.0f);                           // the attack is lifted
    CHECK (tailTail == Approx (12.0f).margin (0.5f));
    CHECK (tailAttack < hitAttack - 2.0f);
}

TEST_CASE ("Studio EQ stays finite and recovers after a NaN input sample", "[dsp][studioEq]")
{
    auto fx = eqWith (withFree (0, studioEq::Shape::bell, 1000.0f, 6.0f, 1.5f));
    std::vector<float> l (512, 0.1f), r (512, 0.1f);
    l[10] = std::numeric_limits<float>::quiet_NaN();
    r[10] = std::numeric_limits<float>::infinity();
    fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
    for (int i = 0; i < 512; ++i)
    {
        CHECK (std::isfinite (l[static_cast<size_t> (i)]));
        CHECK (std::isfinite (r[static_cast<size_t> (i)]));
    }
}

TEST_CASE ("Studio EQ linear phase re-designs off the audio thread and installs the updated curve (ADR-0127)", "[dsp][studioEq][threads]")
{
    using studioEq::Shape;
    auto values = withFree (0, Shape::bell, 1000.0f, 0.0f, 1.0f);
    values[static_cast<size_t> (studioEq::linearPhaseIndex)] = 1.0f;
    auto fx = eqWith (values);

    // Warm up initial synchronous design (flat 0 dB).
    std::vector<float> bufL (512, 0.0f), bufR (512, 0.0f);
    for (int b = 0; b < 8; ++b)
        fx->process (bufL.data(), bufR.data(), 512, nullptr, nullptr, 120.0);

    // Move band 0 to +9 dB: triggers off-audio-thread redesign without blocking.
    fx->setParam (studioEq::freeGainIndex (0), 9.0f);
    for (int b = 0; b < 8; ++b)   // advance past the 30 ms throttle so the async job submits
        fx->process (bufL.data(), bufR.data(), 512, nullptr, nullptr, 120.0);

    // Wait briefly for the background worker to finish computing the new partitions, then pump audio to install.
    for (int wait = 0; wait < 50; ++wait)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
        fx->process (bufL.data(), bufR.data(), 256, nullptr, nullptr, 120.0);
    }

    CHECK (sineGainDb (*fx, 1000.0) == Approx (9.0f).margin (0.5));
}

TEST_CASE ("F06 Adaptive Resonance - legacy defaults inactive, APDC exact on enable/bypass, removed signal complement", "[dsp][studioEq][f06]")
{
    // 1. Existing sessions without new params open with resEnabled = false and zero extra latency
    const auto legacyValues = std::vector<float> (static_cast<size_t> (studioEq::linearPhaseIndex + 1), 0.0f);
    const auto legacySettings = studioEq::Settings::fromValues (legacyValues);
    CHECK_FALSE (legacySettings.resEnabled);
    CHECK_FALSE (legacySettings.resListen);
    CHECK (studioEq::specs()[static_cast<size_t> (studioEq::lowCutIndex)].id == std::string ("lowCut"));
    CHECK (studioEq::specs()[static_cast<size_t> (studioEq::linearPhaseIndex)].id == std::string ("linearPhase"));
    CHECK (studioEq::specs()[static_cast<size_t> (studioEq::resEnabledIndex)].id == std::string ("resEnabled"));

    auto fx = eqWith (defaults());
    CHECK (fx->latencySamples() == 0);

    // 2. Enabling resEnabled reports exact resLatency (1024 smp); disabling returns to 0
    fx->setParam (studioEq::resEnabledIndex, 1.0f);
    CHECK (fx->latencySamples() == studioEq::resLatency);
    fx->setParam (studioEq::linearPhaseIndex, 1.0f);
    CHECK (fx->latencySamples() == studioEq::linearPhaseLatency + studioEq::resLatency);
    fx->setParam (studioEq::linearPhaseIndex, 0.0f);
    CHECK (fx->latencySamples() == studioEq::resLatency);

    // Impulse alignment verification: peak lands at exact latencySamples() = 1024!
    {
        fx->setParam (studioEq::resSensIndex, 0.0f); // No cut on flat broadband impulse -> unity delay check
        fx->reset();
        constexpr int n = studioEq::resLatency * 3;
        std::vector<float> l (n, 0.0f), r (n, 0.0f);
        l[0] = r[0] = 1.0f;
        for (int s = 0; s < n; s += 256)
            fx->process (l.data() + s, r.data() + s, std::min (256, n - s), nullptr, nullptr, 120.0);
        const auto peakIdx = std::max_element (l.begin(), l.end(), [] (float a, float b) { return std::fabs (a) < std::fabs (b); }) - l.begin();
        CHECK (peakIdx == studioEq::resLatency);
        CHECK (l[static_cast<size_t> (peakIdx)] == Approx (1.0f).margin (0.02f));
    }

    // 3. Removed-signal audition complement: processed + removed == dryDelayed (< 1e-4)
    {
        auto vWet = defaults();
        vWet[static_cast<size_t> (studioEq::resEnabledIndex)] = 1.0f;
        vWet[static_cast<size_t> (studioEq::resSensIndex)] = 85.0f;
        vWet[static_cast<size_t> (studioEq::resMaxCutIndex)] = 9.0f;
        auto vRem = vWet;
        vRem[static_cast<size_t> (studioEq::resListenIndex)] = 1.0f;

        auto fxWet = eqWith (vWet);
        auto fxRem = eqWith (vRem);

        constexpr double sr = 48000.0;
        constexpr int n = 24000;
        std::vector<float> inL (n), inR (n);
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float x = static_cast<float> (0.20 * std::sin (2.0 * std::numbers::pi * 300.0 * t)
                                              + 0.35 * std::sin (2.0 * std::numbers::pi * 2800.0 * t));
            inL[static_cast<size_t> (i)] = x;
            inR[static_cast<size_t> (i)] = x;
        }
        auto wetL = inL, wetR = inR;
        auto remL = inL, remR = inR;
        for (int s = 0; s < n; s += 256)
        {
            const int cnt = std::min (256, n - s);
            fxWet->process (wetL.data() + s, wetR.data() + s, cnt, nullptr, nullptr, 120.0);
            fxRem->process (remL.data() + s, remR.data() + s, cnt, nullptr, nullptr, 120.0);
        }

        float maxErr = 0.0f;
        for (int i = studioEq::resLatency; i < n; ++i)
        {
            const float expected = inL[static_cast<size_t> (i - studioEq::resLatency)];
            const float sum = wetL[static_cast<size_t> (i)] + remL[static_cast<size_t> (i)];
            maxErr = std::max (maxErr, std::abs (sum - expected));
        }
        CHECK (maxErr < 1.0e-4f);

        // Lock-free telemetry curve reflects active attenuation around 2.8 kHz
        std::array<float, studioEq::resCurvePoints> curve {};
        REQUIRE (studioEq::readResonanceCurve (*fxWet, curve.data(), static_cast<int> (curve.size())) == studioEq::resCurvePoints);
        const float minCurveDb = *std::min_element (curve.begin(), curve.end());
        CHECK (minCurveDb < -2.0f);
        CHECK (minCurveDb >= -9.05f); // Strictly within 9 dB cap
    }

    // Disabling returns latency to 0
    fx->setParam (studioEq::resEnabledIndex, 0.0f);
    CHECK (fx->latencySamples() == 0);
}

TEST_CASE ("F06 Adaptive Resonance - tracks sweeping narrow peak better than fixed notch, honors cap, preserves consonants/pick/vibrato", "[dsp][studioEq][f06]")
{
    constexpr double sr = 48000.0;
    constexpr int n = static_cast<int> (sr * 2.0);

    // Build vocal/guitar signal with narrow harsh resonance sweeping continuously 1500 Hz -> 4500 Hz
    std::vector<float> base (n, 0.0f), resTone (n, 0.0f), mixed (n, 0.0f);
    double phase = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        // Vocal fundamental with 5.5 Hz vibrato (±4%) at 240 Hz (below resLowHz = 500 Hz)
        const double vibPhase = 2.0 * std::numbers::pi * 240.0 * t + 0.6 * std::sin (2.0 * std::numbers::pi * 5.5 * t);
        base[static_cast<size_t> (i)] = static_cast<float> (0.14 * std::sin (vibPhase));
        // Sweeping harsh peak 1500 -> 4500 Hz
        const double fSweep = 1500.0 + 3000.0 * (t / 2.0);
        phase += 2.0 * std::numbers::pi * fSweep / sr;
        resTone[static_cast<size_t> (i)] = static_cast<float> (0.35 * std::sin (phase));
        mixed[static_cast<size_t> (i)] = base[static_cast<size_t> (i)] + resTone[static_cast<size_t> (i)];
    }

    // 1. Adaptive Resonance (cap = 6 dB, low = 500 Hz, high = 10 kHz, sens = 80%)
    auto vAdap = defaults();
    vAdap[static_cast<size_t> (studioEq::resEnabledIndex)]   = 1.0f;
    vAdap[static_cast<size_t> (studioEq::resLowHzIndex)]     = 500.0f;
    vAdap[static_cast<size_t> (studioEq::resHighHzIndex)]    = 10000.0f;
    vAdap[static_cast<size_t> (studioEq::resSensIndex)]      = 80.0f;
    vAdap[static_cast<size_t> (studioEq::resMaxCutIndex)]    = 6.0f;
    vAdap[static_cast<size_t> (studioEq::resAttackIndex)]    = 15.0f;
    vAdap[static_cast<size_t> (studioEq::resReleaseIndex)]   = 100.0f;
    vAdap[static_cast<size_t> (studioEq::resTransientIndex)] = 85.0f;
    auto fxAdap = eqWith (vAdap);

    // 2. Static fixed notch at 1800 Hz for comparison
    auto vNotch = withFree (0, studioEq::Shape::notch, 1800.0f, -12.0f, 8.0f);
    auto fxNotch = eqWith (vNotch);

    auto adapL = mixed, adapR = mixed;
    auto notchL = mixed, notchR = mixed;
    for (int s = 0; s < n; s += 256)
    {
        const int cnt = std::min (256, n - s);
        fxAdap->process (adapL.data() + s, adapR.data() + s, cnt, nullptr, nullptr, 120.0);
        fxNotch->process (notchL.data() + s, notchR.data() + s, cnt, nullptr, nullptr, 120.0);
    }

    // Measure late sweep (1.0..1.9 s, where peak has swept across 3000..4350 Hz, far past the static 1800 Hz notch)
    auto rmsWindow = [] (const std::vector<float>& x, int a, int b)
    {
        double s = 0.0;
        for (int i = a; i < b; ++i) s += static_cast<double> (x[static_cast<size_t> (i)]) * static_cast<double> (x[static_cast<size_t> (i)]);
        return static_cast<float> (std::sqrt (s / static_cast<double> (b - a)));
    };
    const int w0 = static_cast<int> (1.0 * sr) + studioEq::resLatency;
    const int w1 = static_cast<int> (1.9 * sr);
    const float dryRms   = rmsWindow (mixed,  w0 - studioEq::resLatency, w1 - studioEq::resLatency);
    const float adapRms  = rmsWindow (adapL,  w0, w1);
    const float notchRms = rmsWindow (notchL, w0 - studioEq::resLatency, w1 - studioEq::resLatency);

    const float adapDropDb  = 20.0f * std::log10 ((dryRms + 1.0e-7f) / (adapRms + 1.0e-7f));
    const float notchDropDb = 20.0f * std::log10 ((dryRms + 1.0e-7f) / (notchRms + 1.0e-7f));

    // Adaptive tracks the moving peak far better than the fixed notch, and strictly obeys the 6 dB cap!
    CHECK (adapDropDb > 3.5f);
    CHECK (adapDropDb > notchDropDb + 3.0f);
    CHECK (adapDropDb <= 6.3f);

    // 3. Broadband consonant ('s' noise) + guitar pick attack + vocal vibrato survive cleanly (< 1.5 dB change)
    {
        auto fxClean = eqWith (vAdap);
        std::vector<float> testSig (static_cast<size_t> (sr * 1.2), 0.0f);
        std::uint32_t rng = 0xF06123u;
        // Vibrato vowel 0.0..0.4 s
        for (int i = 0; i < static_cast<int> (0.4 * sr); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            testSig[static_cast<size_t> (i)] = static_cast<float> (0.25 * std::sin (2.0 * std::numbers::pi * 240.0 * t + 0.6 * std::sin (2.0 * std::numbers::pi * 5.5 * t)));
        }
        // Broadband consonant 's' 0.45..0.65 s
        float prev = 0.0f;
        for (int i = static_cast<int> (0.45 * sr); i < static_cast<int> (0.65 * sr); ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float wn = (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32768.0f) - 1.0f;
            const float hp = wn - 0.85f * prev;
            prev = wn;
            testSig[static_cast<size_t> (i)] = 0.20f * hp;
        }
        // Guitar pick attack transient at 0.80 s (20 ms sharp burst)
        for (int i = 0; i < static_cast<int> (0.020 * sr); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double env = std::exp (-t * 150.0);
            testSig[static_cast<size_t> (static_cast<int> (0.80 * sr) + i)] = static_cast<float> (0.50 * env * std::sin (2.0 * std::numbers::pi * 2600.0 * t));
        }

        auto outL = testSig, outR = testSig;
        for (size_t s = 0; s < testSig.size(); s += 256)
        {
            const int cnt = static_cast<int> (std::min<size_t> (256, testSig.size() - s));
            fxClean->process (outL.data() + s, outR.data() + s, cnt, nullptr, nullptr, 120.0);
        }

        auto checkPreserved = [&] (double t0, double t1, float maxDropDb)
        {
            const int a = static_cast<int> (t0 * sr);
            const int b = static_cast<int> (t1 * sr);
            const float rIn  = rmsWindow (testSig, a, b);
            const float rOut = rmsWindow (outL, a + studioEq::resLatency, b + studioEq::resLatency);
            const float diffDb = std::abs (20.0f * std::log10 ((rOut + 1.0e-7f) / (rIn + 1.0e-7f)));
            CHECK (diffDb < maxDropDb);
        };
        checkPreserved (0.10, 0.35, 0.5f);  // Vocal vibrato preserved
        checkPreserved (0.47, 0.62, 1.5f);  // Broadband consonant preserved
        checkPreserved (0.80, 0.818, 2.0f); // Guitar pick transient preserved
    }
}
