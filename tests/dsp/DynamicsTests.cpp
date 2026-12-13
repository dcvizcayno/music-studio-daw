#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Dynamics.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <string>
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
    CHECK (std::string (displayName (EffectType::fetCompressor)) == "FET compressor");
    CHECK (std::string (displayName (EffectType::optoLeveler)) == "Opto leveler");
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
    CHECK (builtInPresets (EffectType::reverb).empty());   // the old Reverb keeps no list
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
