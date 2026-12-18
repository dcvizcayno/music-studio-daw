#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Dynamics.h>
#include <ms/dsp/Loudness.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace ms::dsp;
using Catch::Approx;

namespace
{
    constexpr double sr = 48000.0;

    std::unique_ptr<Effect> make (EffectType type, const std::vector<std::pair<int, float>>& params = {})
    {
        auto fx = createEffect (type);
        const auto& specs = paramSpecs (type);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        for (const auto& [index, value] : params)
            fx->setParam (index, value);
        fx->prepare (sr, 512);
        return fx;
    }

    /** Runs a sine through the effect in 512-sample blocks; returns the peak of the second half in dB. */
    float outputPeakDb (Effect& fx, float amplitude, double freq = 1000.0, int seconds = 1)
    {
        const int n = static_cast<int> (sr) * seconds;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = amplitude * static_cast<float> (std::sin (2.0 * std::numbers::pi * freq * i / sr));
        for (int i = 0; i < n; i += 512)
            fx.process (l.data() + i, r.data() + i, std::min (512, n - i), nullptr, nullptr, 120.0);
        float peak = 0.0f;
        for (int i = n / 2; i < n; ++i)
            peak = std::max (peak, std::fabs (l[static_cast<size_t> (i)]));
        return 20.0f * std::log10 (std::max (peak, 1.0e-9f));
    }

    float inDb (float amplitude) { return 20.0f * std::log10 (amplitude); }
}

TEST_CASE ("FET and Opto are registered with stable ids", "[dsp][dynamics]")
{
    CHECK (effectTypeFromString ("fetCompressor") == EffectType::fetCompressor);
    CHECK (effectTypeFromString ("optoLeveler") == EffectType::optoLeveler);
    CHECK (std::string (displayName (EffectType::fetCompressor)) == "Mr FET");
    CHECK (std::string (displayName (EffectType::optoLeveler)) == "Mr Opto");
    CHECK (supportsSidechain (EffectType::fetCompressor));
    CHECK (supportsSidechain (EffectType::optoLeveler));
    CHECK (std::count (allEffectTypes.begin(), allEffectTypes.end(), EffectType::fetCompressor) == 1);
    for (auto type : { EffectType::fetCompressor, EffectType::optoLeveler })
    {
        const auto& specs = paramSpecs (type);
        REQUIRE (static_cast<int> (specs.size()) <= maxParams);
        std::set<std::string> ids;
        for (const auto& s : specs)
        {
            ids.insert (s.id);
            CHECK (s.defaultValue >= s.min);
            CHECK (s.defaultValue <= s.max);
        }
        CHECK (ids.size() == specs.size());
    }
    CHECK (paramIndex (EffectType::fetCompressor, "compress") == fet::compressIndex);
    CHECK (paramIndex (EffectType::optoLeveler, "mix") == opto::mixIndex);
}

TEST_CASE ("FET dials match the times in the preset sheet", "[dsp][dynamics]")
{
    CHECK (fet::attackMs (1.0f) == Approx (0.8f));
    CHECK (fet::attackMs (3.0f) == Approx (0.45f));
    CHECK (fet::attackMs (7.0f) == Approx (0.02f));
    CHECK (fet::releaseMs (1.0f) == Approx (1100.0f));
    CHECK (fet::releaseMs (6.0f) == Approx (100.0f));
    CHECK (fet::releaseMs (7.0f) == Approx (50.0f));
    for (float d = 1.0f; d < 7.0f; d += 0.25f)
    {
        CHECK (fet::attackMs (d + 0.25f) < fet::attackMs (d));   // higher dial = faster
        CHECK (fet::releaseMs (d + 0.25f) < fet::releaseMs (d));
    }
}

TEST_CASE ("FET compresses loud signals and leaves quiet ones", "[dsp][dynamics]")
{
    SECTION ("quiet signal below threshold passes at unity")
    {
        auto fx = make (EffectType::fetCompressor, { { fet::colourIndex, 0.0f } });
        CHECK (outputPeakDb (*fx, 0.05f) == Approx (inDb (0.05f)).margin (0.3));
        CHECK (fx->gainReductionDb() > -0.5f);
    }
    SECTION ("loud signal is reduced by about the ratio")
    {
        auto fx = make (EffectType::fetCompressor, { { fet::colourIndex, 0.0f }, { fet::ratioIndex, 4.0f } });
        const auto out = outputPeakDb (*fx, 1.0f);   // 0 dBFS, 10 dB over the threshold
        CHECK (out == Approx (fet::thresholdDb + 10.0f / 4.0f).margin (1.0));
        CHECK (fx->gainReductionDb() < -6.0f);
    }
    SECTION ("All reduces harder than ratio 20")
    {
        auto twenty = make (EffectType::fetCompressor, { { fet::colourIndex, 0.0f }, { fet::ratioIndex, 20.0f } });
        auto all = make (EffectType::fetCompressor, { { fet::colourIndex, 0.0f }, { fet::allIndex, 1.0f } });
        CHECK (outputPeakDb (*all, 1.0f) < outputPeakDb (*twenty, 1.0f) - 1.0f);
    }
    SECTION ("Compress off adds colour only, no gain reduction")
    {
        auto fx = make (EffectType::fetCompressor, { { fet::compressIndex, 0.0f }, { fet::colourIndex, 0.0f } });
        CHECK (outputPeakDb (*fx, 1.0f) == Approx (0.0f).margin (0.1));
        CHECK (fx->gainReductionDb() == 0.0f);
    }
    SECTION ("Mix 0 is the dry signal")
    {
        auto fx = make (EffectType::fetCompressor, { { fet::mixIndex, 0.0f }, { fet::inputIndex, 24.0f } });
        CHECK (outputPeakDb (*fx, 0.5f) == Approx (inDb (0.5f)).margin (0.05));
    }
    SECTION ("Key cut makes it ignore deep lows")
    {
        auto open = make (EffectType::fetCompressor, { { fet::colourIndex, 0.0f } });
        auto cut = make (EffectType::fetCompressor, { { fet::colourIndex, 0.0f }, { fet::keyCutIndex, 300.0f } });
        CHECK (outputPeakDb (*cut, 1.0f, 40.0) > outputPeakDb (*open, 1.0f, 40.0) + 3.0f);
    }
}

TEST_CASE ("FET colour adds harmonics but stays bounded and centred", "[dsp][dynamics]")
{
    auto fx = make (EffectType::fetCompressor, { { fet::compressIndex, 0.0f }, { fet::colourIndex, 1.0f } });
    const int n = 48000;
    std::vector<float> l (n), r (n);
    for (int i = 0; i < n; ++i)
        l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.8f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 200.0 * i / sr));
    fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
    double sum = 0.0;
    float peak = 0.0f;
    for (int i = n / 2; i < n; ++i)
    {
        sum += l[static_cast<size_t> (i)];
        peak = std::max (peak, std::fabs (l[static_cast<size_t> (i)]));
        REQUIRE (std::isfinite (l[static_cast<size_t> (i)]));
    }
    CHECK (std::fabs (sum / (n / 2)) < 0.01);   // DC blocker keeps it centred
    CHECK (peak < 0.8f);                       // soft curve rounds the peaks
    CHECK (peak > 0.3f);
}

TEST_CASE ("FET colour stays bounded at full Input drive (speaker safety)", "[dsp][dynamics][safety]")
{
    // Audit C3: the even-harmonic term squared the raw driven signal, so +48 dB of Input with
    // Compress off reached about +65 dBFS. The colour stage must stay bounded for any finite input.
    struct Case { float compress, all; };
    for (const auto c : { Case { 0.0f, 0.0f }, Case { 1.0f, 0.0f }, Case { 1.0f, 1.0f }, Case { 0.0f, 1.0f } })
        for (const double freq : { 40.0, 1000.0 })
        {
            auto fx = make (EffectType::fetCompressor, { { fet::inputIndex, 48.0f }, { fet::colourIndex, 1.0f },
                                                         { fet::compressIndex, c.compress }, { fet::allIndex, c.all } });
            const auto peak = outputPeakDb (*fx, 1.0f, freq);
            INFO ("compress " << c.compress << " all " << c.all << " freq " << freq);
            REQUIRE (std::isfinite (peak));
            CHECK (peak < 6.0f);
        }
}

TEST_CASE ("Opto colour stays bounded at full gain", "[dsp][dynamics][safety]")
{
    auto fx = make (EffectType::optoLeveler, { { opto::gainIndex, 100.0f }, { opto::colourIndex, 1.0f },
                                               { opto::peakReductionIndex, 0.0f } });
    const auto peak = outputPeakDb (*fx, 1.0f, 60.0);
    REQUIRE (std::isfinite (peak));
    CHECK (peak < 6.0f);
}

TEST_CASE ("Opto levels slowly and its release slows after long compression", "[dsp][dynamics]")
{
    SECTION ("peak reduction sets how much it levels")
    {
        auto light = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 20.0f }, { opto::colourIndex, 0.0f } });
        auto heavy = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 60.0f }, { opto::colourIndex, 0.0f } });
        const auto a = outputPeakDb (*light, 0.5f), b = outputPeakDb (*heavy, 0.5f);
        CHECK (b < a - 6.0f);
        CHECK (heavy->gainReductionDb() < -6.0f);
    }
    SECTION ("limit is firmer than compress")
    {
        auto comp = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 60.0f }, { opto::colourIndex, 0.0f } });
        auto lim = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 60.0f }, { opto::limitIndex, 1.0f }, { opto::colourIndex, 0.0f } });
        CHECK (outputPeakDb (*lim, 0.5f) < outputPeakDb (*comp, 0.5f) - 2.0f);
    }
    SECTION ("gain 40 is unity make-up, each step half a dB")
    {
        CHECK (opto::makeupDb (40.0f) == 0.0f);
        CHECK (opto::makeupDb (50.0f) == Approx (5.0f));
        CHECK (opto::thresholdDb (40.0f) == Approx (-20.0f));
        auto fx = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 0.0f }, { opto::gainIndex, 50.0f }, { opto::colourIndex, 0.0f } });
        CHECK (outputPeakDb (*fx, 0.1f) == Approx (inDb (0.1f) + 5.0f).margin (0.3));
    }
    SECTION ("recovery after a long loud passage is slower than after a short one")
    {
        auto recoveryDb = [] (int loudSeconds)
        {
            auto fx = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 70.0f }, { opto::colourIndex, 0.0f } });
            const int loud = static_cast<int> (sr) * loudSeconds / 10;
            std::vector<float> l (512), r (512);
            int t = 0;
            for (; t < loud; t += 512)
            {
                for (int i = 0; i < 512; ++i)
                    l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.7f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * (t + i) / sr));
                fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
            }
            // 150 ms of silence, then read how much reduction is still held.
            for (int s = 0; s < static_cast<int> (sr * 0.15); s += 512)
            {
                std::fill (l.begin(), l.end(), 0.0f);
                std::fill (r.begin(), r.end(), 0.0f);
                fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
            }
            return fx->gainReductionDb();
        };
        const auto afterShort = recoveryDb (1);    // 0.1 s loud
        const auto afterLong = recoveryDb (40);    // 4 s loud
        CHECK (afterLong < afterShort - 1.0f);     // more reduction still held
    }
    SECTION ("HF emphasis reacts more to highs")
    {
        auto flat = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 50.0f }, { opto::colourIndex, 0.0f } });
        auto bright = make (EffectType::optoLeveler, { { opto::peakReductionIndex, 50.0f }, { opto::emphasisIndex, 1.0f }, { opto::colourIndex, 0.0f } });
        CHECK (outputPeakDb (*bright, 0.3f, 8000.0) < outputPeakDb (*flat, 0.3f, 8000.0) - 2.0f);
    }
}

TEST_CASE ("Built-in dynamics presets are complete and in range", "[dsp][dynamics][presets]")
{
    CHECK (builtInPresets (EffectType::fetCompressor).size() == 10);
    CHECK (builtInPresets (EffectType::optoLeveler).size() == 10);
    CHECK (builtInPresets (EffectType::reverb).size() == 40);   // Mr Reverb factory bank (40 presets)
    std::set<std::string> ids;
    for (auto type : { EffectType::fetCompressor, EffectType::optoLeveler })
        for (const auto& p : builtInPresets (type))
        {
            INFO (p.id);
            CHECK (ids.insert (p.id).second);
            CHECK_FALSE (p.name.empty());
            CHECK_FALSE (p.group.empty());
            CHECK_FALSE (p.description.empty());
            CHECK (p.description.find ("\xe2\x80\x94") == std::string::npos);   // no em dashes
            for (const auto& [id, value] : p.params)
            {
                const int index = paramIndex (type, id);
                REQUIRE (index >= 0);
                const auto& spec = paramSpecs (type)[static_cast<size_t> (index)];
                CHECK (value >= spec.min);
                CHECK (value <= spec.max);
            }
            const auto values = valuesFor (type, p);
            CHECK (values.size() == paramSpecs (type).size());
            if (! p.pairWith.empty())
            {
                EffectType pairType {};
                const auto* other = findBuiltInPreset (p.pairWith, &pairType);
                REQUIRE (other != nullptr);
                CHECK (pairType == EffectType::optoLeveler);
                CHECK (type == EffectType::fetCompressor);
            }
        }
    EffectType t {};
    REQUIRE (findBuiltInPreset ("vocalLeadCatch", &t) != nullptr);
    CHECK (t == EffectType::fetCompressor);
    CHECK (findBuiltInPreset ("nope") == nullptr);
}

TEST_CASE ("Lead vocal pair lands near its reduction targets", "[dsp][dynamics][presets]")
{
    // A steady tone at a typical vocal level (-12 dBFS); real vocals move, so this is a rough check.
    for (const char* id : { "vocalLeadCatch", "vocalLeadLevel" })
    {
        INFO (id);
        EffectType type {};
        const auto* p = findBuiltInPreset (id, &type);
        REQUIRE (p != nullptr);
        auto fx = createEffect (type);
        const auto values = valuesFor (type, *p);
        for (size_t i = 0; i < values.size(); ++i)
            fx->setParam (static_cast<int> (i), values[i]);
        fx->prepare (sr, 512);
        outputPeakDb (*fx, 0.25f);
        CHECK (fx->gainReductionDb() < -1.0f);
        CHECK (fx->gainReductionDb() > -7.0f);
    }
}

TEST_CASE ("Mr Limiter built-in presets: 40 unique presets across 5 groups, valid pre-clamp ranges", "[dsp][limiter][presets]")
{
    const auto& presets = builtInPresets (EffectType::limiter);
    REQUIRE (presets.size() == 40);

    // Global ID uniqueness across all built-in effects (no cross-effect collisions).
    std::set<std::string> globalIds;
    for (const auto type : allEffectTypes)
        for (const auto& p : builtInPresets (type))
        {
            INFO (std::string (toString (type)) + ":" + p.id);
            CHECK (globalIds.insert (p.id).second);
        }

    std::map<std::string, int> groupCounts;
    std::set<std::string> limiterNames;
    std::set<std::tuple<int, int, int>> distinctTriples;

    const auto& specs = paramSpecs (EffectType::limiter);
    REQUIRE (specs.size() == 3);
    const int ceilingIdx = paramIndex (EffectType::limiter, "ceiling");
    const int gainIdx = paramIndex (EffectType::limiter, "gain");
    const int releaseIdx = paramIndex (EffectType::limiter, "release");
    REQUIRE (ceilingIdx >= 0);
    REQUIRE (gainIdx >= 0);
    REQUIRE (releaseIdx >= 0);

    for (const auto& p : presets)
    {
        INFO (p.id);
        CHECK_FALSE (p.id.empty());
        CHECK_FALSE (p.name.empty());
        CHECK (limiterNames.insert (p.name).second);
        CHECK_FALSE (p.group.empty());
        CHECK_FALSE (p.description.empty());
        CHECK (p.description.find ("\xe2\x80\x94") == std::string::npos);   // no em dashes
        CHECK (p.pairWith.empty());
        CHECK (p.feedsInto.empty());
        CHECK_FALSE (p.sendDb.has_value());

        ++groupCounts[p.group];

        EffectType resolved {};
        const auto* found = findBuiltInPreset (p.id, &resolved);
        REQUIRE (found == &p);
        CHECK (resolved == EffectType::limiter);

        REQUIRE (p.params.size() == 3);
        std::set<std::string> seenKeys;
        float rawCeiling = 0.0f, rawGain = 0.0f, rawRelease = 0.0f;
        for (const auto& [paramId, rawVal] : p.params)
        {
            CHECK (seenKeys.insert (paramId).second);
            const int idx = paramIndex (EffectType::limiter, paramId);
            REQUIRE (idx >= 0);
            const auto& spec = specs[static_cast<size_t> (idx)];
            CHECK (std::isfinite (rawVal));
            // Verify raw preset values are in-range BEFORE valuesFor() clamping.
            CHECK (rawVal >= spec.min);
            CHECK (rawVal <= spec.max);
            if (paramId == "ceiling")      rawCeiling = rawVal;
            else if (paramId == "gain")    rawGain = rawVal;
            else if (paramId == "release") rawRelease = rawVal;
        }
        CHECK (seenKeys == std::set<std::string> { "ceiling", "gain", "release" });

        const auto values = valuesFor (EffectType::limiter, p);
        REQUIRE (values.size() == 3);
        CHECK (values[static_cast<size_t> (ceilingIdx)] == Approx (rawCeiling));
        CHECK (values[static_cast<size_t> (gainIdx)] == Approx (rawGain));
        CHECK (values[static_cast<size_t> (releaseIdx)] == Approx (rawRelease));

        // All 40 presets must define distinct (ceiling, gain, release) combinations.
        const auto key = std::make_tuple (static_cast<int> (std::lround (rawCeiling * 100.0f)),
                                          static_cast<int> (std::lround (rawGain * 100.0f)),
                                          static_cast<int> (std::lround (rawRelease * 100.0f)));
        CHECK (distinctTriples.insert (key).second);
    }

    CHECK (groupCounts.size() == 5);
    CHECK (groupCounts["Master"] == 8);
    CHECK (groupCounts["Genre"] == 10);
    CHECK (groupCounts["Vocals"] == 6);
    CHECK (groupCounts["Bus"] == 8);
    CHECK (groupCounts["Utility"] == 8);

    // Default Clean must match stock Mr Limiter defaults exactly.
    {
        EffectType t {};
        const auto* defClean = findBuiltInPreset ("mrLimiterDefaultClean", &t);
        REQUIRE (defClean != nullptr);
        CHECK (t == EffectType::limiter);
        const auto vals = valuesFor (EffectType::limiter, *defClean);
        for (size_t i = 0; i < specs.size(); ++i)
            CHECK (vals[i] == Approx (specs[i].defaultValue));
    }

    // Recall & switch-back checks: switching across presets leaves zero stale state.
    {
        auto fx = createEffect (EffectType::limiter);
        auto loadById = [&] (const char* id)
        {
            EffectType t {};
            const auto* p = findBuiltInPreset (id, &t);
            REQUIRE (p != nullptr);
            REQUIRE (t == EffectType::limiter);
            const auto vals = valuesFor (EffectType::limiter, *p);
            for (size_t i = 0; i < vals.size(); ++i)
                fx->setParam (static_cast<int> (i), vals[i]);
        };

        loadById ("mrLimiterAcousticPop");
        CHECK (fx->param (ceilingIdx) == Approx (-1.2f));
        CHECK (fx->param (gainIdx) == Approx (0.5f));
        CHECK (fx->param (releaseIdx) == Approx (135.0f));

        loadById ("mrLimiterLoudnessStressTest");
        CHECK (fx->param (ceilingIdx) == Approx (-1.0f));
        CHECK (fx->param (gainIdx) == Approx (5.0f));
        CHECK (fx->param (releaseIdx) == Approx (65.0f));

        loadById ("mrLimiterAcousticPop");
        CHECK (fx->param (ceilingIdx) == Approx (-1.2f));
        CHECK (fx->param (gainIdx) == Approx (0.5f));
        CHECK (fx->param (releaseIdx) == Approx (135.0f));
    }
}

TEST_CASE ("Mr Limiter presets match manual DSP, hold true-peak ceiling and keep 87-sample latency", "[dsp][limiter][presets]")
{
    const auto& presets = builtInPresets (EffectType::limiter);
    REQUIRE (presets.size() == 40);

    const int ceilingIdx = paramIndex (EffectType::limiter, "ceiling");
    const int gainIdx = paramIndex (EffectType::limiter, "gain");
    const int releaseIdx = paramIndex (EffectType::limiter, "release");

    // 0.5 s stereo multi-tone + sharp spikes (+6 dBFS nominal peaks) to exercise limiting across all presets.
    constexpr int totalSamples = 24000;
    constexpr int blockSize = 512;
    std::vector<float> srcL (totalSamples), srcR (totalSamples);
    const double twoPi = 2.0 * std::numbers::pi;
    for (int i = 0; i < totalSamples; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        srcL[static_cast<size_t> (i)] = static_cast<float> (0.9 * std::sin (twoPi * 220.0 * t)
                                                            + 0.6 * std::sin (twoPi * 997.0 * t)
                                                            + 0.35 * std::sin (twoPi * 6000.0 * t));
        srcR[static_cast<size_t> (i)] = static_cast<float> (0.85 * std::sin (twoPi * 330.0 * t)
                                                            + 0.6 * std::sin (twoPi * 1493.0 * t)
                                                            + 0.35 * std::sin (twoPi * 8000.0 * t));
        if (i % 4000 == 1200)
        {
            srcL[static_cast<size_t> (i)] = 3.0f;
            srcR[static_cast<size_t> (i)] = -3.0f;
        }
    }

    for (const auto& p : presets)
    {
        INFO (p.id);
        auto fxPreset = createEffect (EffectType::limiter);
        auto fxManual = createEffect (EffectType::limiter);

        const auto values = valuesFor (EffectType::limiter, p);
        for (size_t i = 0; i < values.size(); ++i)
            fxPreset->setParam (static_cast<int> (i), values[i]);

        float ceilingDb = -1.0f, gainDb = 0.0f, releaseMs = 60.0f;
        for (const auto& [k, v] : p.params)
        {
            if (k == "ceiling")      ceilingDb = v;
            else if (k == "gain")    gainDb = v;
            else if (k == "release") releaseMs = v;
        }
        fxManual->setParam (ceilingIdx, ceilingDb);
        fxManual->setParam (gainIdx, gainDb);
        fxManual->setParam (releaseIdx, releaseMs);

        fxPreset->prepare (sr, blockSize);
        fxManual->prepare (sr, blockSize);

        // Latency must stay bit-exact at 87 samples (72 look-ahead + 15 true-peak interpolator reach).
        CHECK (fxPreset->latencySamples() == 87);
        CHECK (fxManual->latencySamples() == 87);

        auto lA = srcL, rA = srcR;
        auto lB = srcL, rB = srcR;
        for (int pos = 0; pos < totalSamples; pos += blockSize)
        {
            const int n = std::min (blockSize, totalSamples - pos);
            fxPreset->process (lA.data() + pos, rA.data() + pos, n, nullptr, nullptr, 120.0);
            fxManual->process (lB.data() + pos, rB.data() + pos, n, nullptr, nullptr, 120.0);
        }

        float maxSample = 0.0f;
        bool allFinite = true;
        bool exactMatch = true;
        for (int i = 0; i < totalSamples; ++i)
        {
            const float la = lA[static_cast<size_t> (i)];
            const float ra = rA[static_cast<size_t> (i)];
            if (! std::isfinite (la) || ! std::isfinite (ra))
                allFinite = false;
            if (la != lB[static_cast<size_t> (i)] || ra != rB[static_cast<size_t> (i)])
                exactMatch = false;
            maxSample = std::max ({ maxSample, std::abs (la), std::abs (ra) });
        }
        CHECK (allFinite);
        CHECK (exactMatch);

        const float samplePeakDb = 20.0f * std::log10 (std::max (maxSample, 1.0e-12f));
        CHECK (samplePeakDb <= ceilingDb + 0.02f);

        LoudnessMeter meter;
        meter.prepare (sr);
        meter.process (lA.data(), rA.data(), totalSamples);
        CHECK (meter.reading().truePeakDb <= ceilingDb + 0.25f);
        CHECK (fxPreset->gainReductionDb() < 0.0f);
    }
}

// =================================================================================================
// Mr De-esser v5.1 DSP tests (legacy contract, Focus, Tone, De-click, false-positive guard, Learn)
// =================================================================================================
TEST_CASE ("Mr De-esser v5.1 preserves legacy 5-param contract, neutral defaults, and 20 factory presets", "[dsp][deEsser]")
{
    const auto& specs = paramSpecs (EffectType::deEsser);
    REQUIRE (specs.size() == static_cast<size_t> (deEsser::paramCount));
    CHECK (std::string (specs[0].id) == "freq");
    CHECK (std::string (specs[1].id) == "threshold");
    CHECK (std::string (specs[2].id) == "range");
    CHECK (std::string (specs[3].id) == "wide");
    CHECK (std::string (specs[4].id) == "listen");
    CHECK (specs[0].defaultValue == Approx (6500.0f));
    CHECK (specs[1].defaultValue == Approx (-28.0f));
    CHECK (specs[2].defaultValue == Approx (-8.0f));
    CHECK (specs[3].defaultValue == Approx (0.0f));
    CHECK (specs[4].defaultValue == Approx (0.0f));

    // Appended v5.1 controls default strictly to neutral so legacy sessions & presets stay bit-identical
    CHECK (specs[deEsser::focusIndex].defaultValue == Approx (0.0f));
    CHECK (specs[deEsser::essIndex].defaultValue == Approx (1.0f));
    CHECK (specs[deEsser::toneIndex].defaultValue == Approx (0.0f));
    CHECK (specs[deEsser::repairIndex].defaultValue == Approx (0.0f));
    CHECK (specs[deEsser::mixIndex].defaultValue == Approx (100.0f));
    CHECK (specs[deEsser::strengthIndex].defaultValue == Approx (100.0f));

    auto fx = createEffect (EffectType::deEsser);
    REQUIRE (fx != nullptr);
    fx->prepare (sr, 256);
    CHECK (fx->latencySamples() == 0);

    // Every factory preset resolves to neutral extensions even after an advanced state
    const auto& presets = builtInPresets (EffectType::deEsser);
    REQUIRE (presets.size() == 20u);
    for (const auto& pr : presets)
    {
        const auto vals = valuesFor (EffectType::deEsser, pr);
        REQUIRE (vals.size() == specs.size());
        CHECK (vals[deEsser::focusIndex] == Approx (0.0f));
        CHECK (vals[deEsser::essIndex] == Approx (1.0f));
        CHECK (vals[deEsser::toneIndex] == Approx (0.0f));
        CHECK (vals[deEsser::repairIndex] == Approx (0.0f));
        CHECK (vals[deEsser::mixIndex] == Approx (100.0f));
        CHECK (vals[deEsser::listenIndex] == Approx (0.0f));
    }
}

TEST_CASE ("Mr De-esser v5.1 Focus 6-band dynamic EQ, Range clamp, Band scale, and Whole precedence", "[dsp][deEsser]")
{
    auto runTone = [] (const std::vector<std::pair<int, float>>& params, double toneHz, float amp) -> std::pair<float, deEsser::TelemetrySnapshot>
    {
        auto fx = make (EffectType::deEsser, params);
        const int n = 24000;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * std::numbers::pi * toneHz * i / sr));

        double drySq = 0.0, wetSq = 0.0;
        for (int i = n / 2; i < n; ++i)
            drySq += static_cast<double> (l[static_cast<size_t> (i)]) * static_cast<double> (l[static_cast<size_t> (i)]);

        for (int pos = 0; pos < n; pos += 256)
            fx->process (l.data() + pos, r.data() + pos, std::min (256, n - pos), nullptr, nullptr, 120.0);

        for (int i = n / 2; i < n; ++i)
            wetSq += static_cast<double> (l[static_cast<size_t> (i)]) * static_cast<double> (l[static_cast<size_t> (i)]);

        deEsser::TelemetrySnapshot snap {};
        CHECK (deEsser::readTelemetry (*fx, snap));
        const float deltaDb = 10.0f * static_cast<float> (std::log10 (std::max (wetSq, 1.0e-18) / std::max (drySq, 1.0e-18)));
        return { deltaDb, snap };
    };

    // Focus cuts targeted 6.25 kHz band and leaves distant 500 Hz tone untouched
    const auto [cutAt6k, snap6k] = runTone ({
        { deEsser::freqIndex, 5500.0f }, { deEsser::thresholdIndex, -30.0f }, { deEsser::rangeIndex, -6.0f },
        { deEsser::focusIndex, 1.0f }, { deEsser::wideIndex, 0.0f }, { deEsser::strengthIndex, 100.0f },
        { deEsser::bandOnIndex (0), 0.0f }, { deEsser::bandOnIndex (1), 1.0f }, { deEsser::bandOnIndex (2), 0.0f },
        { deEsser::bandHzIndex (1), 6250.0f }, { deEsser::bandDepthIndex (1), -6.0f }, { deEsser::bandQIndex (1), 4.0f }
    }, 6250.0, 0.4f);
    CHECK (cutAt6k < -2.5f);
    CHECK (cutAt6k > -6.5f);
    CHECK (snap6k.bandReductionDb[1] < -2.0f);
    CHECK (snap6k.gainReductionDb <= snap6k.bandReductionDb[1] + 0.05f);

    const auto [cutAt500, snap500] = runTone ({
        { deEsser::freqIndex, 5500.0f }, { deEsser::thresholdIndex, -30.0f }, { deEsser::rangeIndex, -6.0f },
        { deEsser::focusIndex, 1.0f }, { deEsser::wideIndex, 0.0f }
    }, 500.0, 0.4f);
    CHECK (std::abs (cutAt500) < 0.2f);
    CHECK (std::abs (snap500.gainReductionDb) < 0.2f);

    // Band scale 0% disables focus cuts cleanly
    const auto [cutScale0, snap0] = runTone ({
        { deEsser::freqIndex, 5500.0f }, { deEsser::thresholdIndex, -30.0f }, { deEsser::rangeIndex, -6.0f },
        { deEsser::focusIndex, 1.0f }, { deEsser::strengthIndex, 0.0f }
    }, 6250.0, 0.4f);
    CHECK (std::abs (cutScale0) < 0.1f);
    CHECK (std::abs (snap0.bandReductionDb[1]) < 0.05f);

    // Whole takes deterministic precedence over Focus when both are set (e.g. legacy automation)
    const auto [cutWhole, snapWhole] = runTone ({
        { deEsser::freqIndex, 5500.0f }, { deEsser::thresholdIndex, -30.0f }, { deEsser::rangeIndex, -6.0f },
        { deEsser::focusIndex, 1.0f }, { deEsser::wideIndex, 1.0f }
    }, 6250.0, 0.4f);
    CHECK (cutWhole < -4.0f);
    CHECK (snapWhole.bandReductionDb[1] == Approx (0.0f));
}

TEST_CASE ("Mr De-esser v5.1 Dynamic Tone shapes all 8 profiles, respects Lift/Tame, and bypasses during Listen", "[dsp][deEsser]")
{
    for (int prof = 0; prof < 8; ++prof)
    {
        auto fx = make (EffectType::deEsser, {
            { deEsser::essIndex, 0.0f },
            { deEsser::toneIndex, 1.0f },
            { deEsser::profileIndex, static_cast<float> (prof) },
            { deEsser::liftIndex, 80.0f },
            { deEsser::tameIndex, 80.0f }
        });
        const int n = 16384;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float s = static_cast<float> (0.12 * std::sin (2.0 * std::numbers::pi * 180.0 * t)
                                              + 0.10 * std::sin (2.0 * std::numbers::pi * 1400.0 * t)
                                              + 0.08 * std::sin (2.0 * std::numbers::pi * 6000.0 * t));
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = s;
        }
        for (int pos = 0; pos < n; pos += 256)
            fx->process (l.data() + pos, r.data() + pos, std::min (256, n - pos), nullptr, nullptr, 120.0);

        deEsser::TelemetrySnapshot snap {};
        REQUIRE (deEsser::readTelemetry (*fx, snap));
        const auto tgt = deEsser::toneProfileTargets (prof);
        for (int b = 0; b < 3; ++b)
        {
            if (tgt[static_cast<size_t> (b)] > 0.0f)
                CHECK (snap.toneEqDb[static_cast<size_t> (b)] > 0.05f);
            else
                CHECK (snap.toneEqDb[static_cast<size_t> (b)] < -0.05f);
        }
    }

    // Listen bypasses Tone cleanly
    auto fxListen = make (EffectType::deEsser, {
        { deEsser::toneIndex, 1.0f }, { deEsser::listenIndex, 1.0f }, { deEsser::profileIndex, 5.0f }
    });
    std::vector<float> l (4096, 0.0f), r (4096, 0.0f);
    for (int i = 0; i < 4096; ++i)
        l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.2f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * i / sr));
    fxListen->process (l.data(), r.data(), 4096, nullptr, nullptr, 120.0);
    deEsser::TelemetrySnapshot snapL {};
    REQUIRE (deEsser::readTelemetry (*fxListen, snapL));
    CHECK (snapL.toneEqDb[0] == Approx (0.0f));
    CHECK (snapL.toneEqDb[1] == Approx (0.0f));
    CHECK (snapL.toneEqDb[2] == Approx (0.0f));
}

TEST_CASE ("Mr De-esser v5.1 De-click repairs planted clicks, preserves zero-amount identity, and rejects false positives", "[dsp][deEsser][declick]")
{
    // 1. 7 planted impulses on voiced vocal loop -> detected, repaired, counted once per linked event, audible in Audition
    {
        const int len = static_cast<int> (sr * 4.0);
        std::vector<float> dryL (static_cast<size_t> (len), 0.0f), dryR (static_cast<size_t> (len), 0.0f);
        double phase = 0.0;
        for (int i = 0; i < len; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            phase += 2.0 * std::numbers::pi * 185.0 / sr;
            const float y = static_cast<float> (0.14 * std::sin (phase) + 0.07 * std::sin (phase * 2.0));
            dryL[static_cast<size_t> (i)] = y;
            dryR[static_cast<size_t> (i)] = y * 0.96f;
        }
        for (double ct : { 0.21, 0.69, 1.18, 1.77, 2.17, 3.08, 3.67 })
        {
            const int idx = static_cast<int> (std::llround (ct * sr));
            dryL[static_cast<size_t> (idx)] += 0.71f;
            dryL[static_cast<size_t> (idx + 1)] -= 0.29f;
            dryR[static_cast<size_t> (idx)] += 0.71f;
            dryR[static_cast<size_t> (idx + 1)] -= 0.29f;
        }

        auto fx = make (EffectType::deEsser, {
            { deEsser::essIndex, 0.0f }, { deEsser::repairIndex, 1.0f }, { deEsser::amountIndex, 55.0f }, { deEsser::skewIndex, 0.0f }
        });
        CHECK (fx->latencySamples() == deEsser::declickLookaheadSamples);

        auto outL = dryL, outR = dryR;
        for (int pos = 0; pos < len; pos += 256)
            fx->process (outL.data() + pos, outR.data() + pos, std::min (256, len - pos), nullptr, nullptr, 120.0);

        deEsser::TelemetrySnapshot snap {};
        REQUIRE (deEsser::readTelemetry (*fx, snap));
        CHECK (snap.repairCount == 7u);

        // Audition mode outputs repair-only signal (non-zero on clicks, zero on clean regions)
        auto fxAud = make (EffectType::deEsser, {
            { deEsser::essIndex, 0.0f }, { deEsser::repairIndex, 1.0f }, { deEsser::amountIndex, 55.0f }
        });
        deEsser::setMonitorMode (*fxAud, deEsser::MonitorMode::audition);
        auto audL = dryL, audR = dryR;
        for (int pos = 0; pos < len; pos += 256)
            fxAud->process (audL.data() + pos, audR.data() + pos, std::min (256, len - pos), nullptr, nullptr, 120.0);
        float maxAud = 0.0f;
        for (float v : audL) maxAud = std::max (maxAud, std::fabs (v));
        CHECK (maxAud > 0.2f);

        // Zero amount modifies ZERO samples (latency-aligned identity)
        auto fxZero = make (EffectType::deEsser, {
            { deEsser::essIndex, 0.0f }, { deEsser::repairIndex, 1.0f }, { deEsser::amountIndex, 0.0f }
        });
        auto zL = dryL, zR = dryR;
        for (int pos = 0; pos < len; pos += 256)
            fxZero->process (zL.data() + pos, zR.data() + pos, std::min (256, len - pos), nullptr, nullptr, 120.0);
        deEsser::TelemetrySnapshot snapZ {};
        REQUIRE (deEsser::readTelemetry (*fxZero, snapZ));
        CHECK (snapZ.repairCount == 0u);
        const int lat = fxZero->latencySamples();
        float maxZeroDiff = 0.0f;
        for (int i = lat; i < len; ++i)
            maxZeroDiff = std::max (maxZeroDiff, std::fabs (zL[static_cast<size_t> (i)] - dryL[static_cast<size_t> (i - lat)]));
        CHECK (maxZeroDiff == 0.0f);
    }

    // 2. False-positive immunity check: plosives, breaths, cymbals/hi-hat shimmer, and distorted vocals
    auto countFalsePositives = [] (const std::vector<float>& sig) -> std::uint32_t
    {
        auto fx = make (EffectType::deEsser, {
            { deEsser::essIndex, 0.0f }, { deEsser::repairIndex, 1.0f }, { deEsser::amountIndex, 55.0f }, { deEsser::skewIndex, 0.0f }
        });
        auto l = sig, r = sig;
        for (size_t pos = 0; pos < l.size(); pos += 256)
            fx->process (l.data() + pos, r.data() + pos, static_cast<int> (std::min<size_t> (256, l.size() - pos)), nullptr, nullptr, 120.0);
        deEsser::TelemetrySnapshot snap {};
        (void) deEsser::readTelemetry (*fx, snap);
        return snap.repairCount;
    };

    const int nTest = static_cast<int> (sr * 1.0);
    // Plosive burst (85 Hz strong low-frequency pop)
    {
        std::vector<float> plosive (static_cast<size_t> (nTest), 0.0f);
        for (int i = 0; i < nTest; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double env = std::exp (-std::pow ((t - 0.3) / 0.025, 2.0));
            plosive[static_cast<size_t> (i)] = static_cast<float> (0.85 * env * std::sin (2.0 * std::numbers::pi * 85.0 * t));
        }
        CHECK (countFalsePositives (plosive) == 0u);
    }
    // Breath noise (filtered broadband smooth noise)
    {
        std::vector<float> breath (static_cast<size_t> (nTest), 0.0f);
        std::uint32_t seed = 987654321u;
        float lp = 0.0f;
        for (int i = 0; i < nTest; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const float w = static_cast<float> (static_cast<double> (seed) / 2147483648.0 - 1.0) * 0.08f;
            lp = 0.7f * lp + 0.3f * w;
            breath[static_cast<size_t> (i)] = lp;
        }
        CHECK (countFalsePositives (breath) == 0u);
    }
    // Dense cymbal shimmer (high-frequency multi-partial metallic sound)
    {
        std::vector<float> cymbal (static_cast<size_t> (nTest), 0.0f);
        std::uint32_t seed = 135792468u;
        float prev = 0.0f;
        for (int i = 0; i < nTest; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            seed = seed * 1664525u + 1013904223u;
            const float w = static_cast<float> (static_cast<double> (seed) / 2147483648.0 - 1.0);
            const float hp = (w - prev) * 0.14f;
            prev = w;
            const float partials = static_cast<float> (0.09 * std::sin (2.0 * std::numbers::pi * 5413.0 * t)
                                                     + 0.08 * std::sin (2.0 * std::numbers::pi * 7829.0 * t)
                                                     + 0.07 * std::sin (2.0 * std::numbers::pi * 10331.0 * t));
            cymbal[static_cast<size_t> (i)] = (hp + partials) * static_cast<float> (std::min (1.0, t * 40.0));
        }
        CHECK (countFalsePositives (cymbal) <= 2u);
    }
    // Distorted vocal (soft-clipped rich vocal harmonics)
    {
        std::vector<float> dist (static_cast<size_t> (nTest), 0.0f);
        for (int i = 0; i < nTest; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double raw = 1.4 * std::sin (2.0 * std::numbers::pi * 240.0 * t)
                             + 0.9 * std::sin (2.0 * std::numbers::pi * 720.0 * t)
                             + 0.6 * std::sin (2.0 * std::numbers::pi * 2400.0 * t);
            dist[static_cast<size_t> (i)] = static_cast<float> (0.65 * std::tanh (raw));
        }
        CHECK (countFalsePositives (dist) == 0u);
    }
}

TEST_CASE ("Mr De-esser v5.1 Delta nulls on neutral settings, Mix=0% is dry identity, Learn finds 6.5 kHz, and edge cases stay finite", "[dsp][deEsser]")
{
    // 1. Delta null on neutral Highs (Range = 0 dB -> all-pass phase matched null!)
    {
        auto fx = make (EffectType::deEsser, {
            { deEsser::freqIndex, 6000.0f }, { deEsser::rangeIndex, 0.0f }, { deEsser::wideIndex, 0.0f }
        });
        deEsser::setMonitorMode (*fx, deEsser::MonitorMode::delta);
        const int n = 4096;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] = 0.3f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 6500.0 * i / sr));
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        float maxDelta = 0.0f;
        for (int i = 0; i < n; ++i)
            maxDelta = std::max ({ maxDelta, std::fabs (l[static_cast<size_t> (i)]), std::fabs (r[static_cast<size_t> (i)]) });
        CHECK (maxDelta < 1.0e-5f);
    }

    // 2. Dry Mix = 0% preserves dry signal exactly
    {
        auto fx = make (EffectType::deEsser, {
            { deEsser::thresholdIndex, -45.0f }, { deEsser::rangeIndex, -18.0f }, { deEsser::mixIndex, 0.0f }
        });
        const int n = 2048;
        std::vector<float> dryL (static_cast<size_t> (n)), dryR (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            dryL[static_cast<size_t> (i)] = dryR[static_cast<size_t> (i)] = 0.4f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 7000.0 * i / sr));
        auto l = dryL, r = dryR;
        fx->process (l.data(), r.data(), n, nullptr, nullptr, 120.0);
        float maxDiff = 0.0f;
        for (int i = 0; i < n; ++i)
            maxDiff = std::max (maxDiff, std::fabs (l[static_cast<size_t> (i)] - dryL[static_cast<size_t> (i)]));
        CHECK (maxDiff == 0.0f);
    }

    // 3. Learn finds 6.5 kHz test tone and rejects silence / low-frequency vowels
    {
        const int n = 16384;
        std::vector<float> sL (static_cast<size_t> (n)), sR (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            sL[static_cast<size_t> (i)] = sR[static_cast<size_t> (i)] = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 6500.0 * i / sr));
        const auto lr = deEsser::runLearnAnalysis (sL.data(), sR.data(), n, sr);
        REQUIRE (lr.found);
        CHECK (lr.bandCount >= 1);
        CHECK (lr.bandFreqHz[0] == Approx (6500.0f).margin (250.0f));

        std::vector<float> silence (static_cast<size_t> (n), 0.0f);
        CHECK_FALSE (deEsser::runLearnAnalysis (silence.data(), silence.data(), n, sr).found);

        std::vector<float> vowel (static_cast<size_t> (n), 0.0f);
        for (int i = 0; i < n; ++i)
            vowel[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * i / sr));
        CHECK_FALSE (deEsser::runLearnAnalysis (vowel.data(), vowel.data(), n, sr).found);
    }

    // 4. Multi-SR (44.1/48/96 kHz), multi-block (32/256/512), one-sided stereo, anti-phase & overload stability
    for (double testSr : { 44100.0, 48000.0, 96000.0 })
    {
        for (int blk : { 32, 256, 512 })
        {
            auto fx = createEffect (EffectType::deEsser);
            fx->setParam (deEsser::focusIndex, 1.0f);
            fx->setParam (deEsser::toneIndex, 1.0f);
            fx->setParam (deEsser::repairIndex, 1.0f);
            fx->prepare (testSr, blk);
            std::vector<float> l (static_cast<size_t> (blk * 4), 0.0f);
            std::vector<float> r (static_cast<size_t> (blk * 4), 0.0f);
            for (size_t i = 0; i < l.size(); ++i)
            {
                const float v = 2.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 7000.0 * static_cast<double> (i) / testSr));
                l[i] = v;
                r[i] = (i % 2 == 0) ? -v : 0.0f; // anti-phase + one-sided overload
            }
            for (size_t pos = 0; pos < l.size(); pos += static_cast<size_t> (blk))
                fx->process (l.data() + pos, r.data() + pos, blk, nullptr, nullptr, 120.0);
            for (size_t i = 0; i < l.size(); ++i)
            {
                REQUIRE (std::isfinite (l[i]));
                REQUIRE (std::isfinite (r[i]));
            }
        }
    }
}
