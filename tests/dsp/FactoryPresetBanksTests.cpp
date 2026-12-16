#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrFabPi.h>
#include <ms/dsp/StudioEq.h>
#include <ms/dsp/StudioEqPresets.h>

#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms::dsp;

namespace
{
    struct BankExpectation
    {
        EffectType type;
        size_t count;
        std::map<std::string, size_t> groups;
        bool sparse = false;   // presets name only the settings they change (large banks such as Mr Fab-pi)
    };

    const std::vector<BankExpectation>& batch1Banks()
    {
        static const std::vector<BankExpectation> banks {
            { EffectType::limiter,    40, { { "Master", 8 }, { "Genre", 10 }, { "Vocals", 6 }, { "Bus", 8 }, { "Utility", 8 } } },
            { EffectType::compressor, 40, { { "Vocals", 12 }, { "Drums", 8 }, { "Strings", 6 }, { "Bass", 6 }, { "Bus", 8 } } },
            { EffectType::eq,         40, { { "Vocals", 12 }, { "Strings", 8 }, { "Rhythm", 10 }, { "Keys", 4 }, { "Bus", 6 } } },
            { EffectType::deEsser,    20, { { "Vocals", 10 }, { "Stacks", 4 }, { "Speech", 2 }, { "Music", 4 } } },
            { EffectType::reverb,     40, { { "Vocals", 12 }, { "Rooms", 8 }, { "Music", 12 }, { "Returns", 8 } } },
            { EffectType::delay,      30, { { "Slap", 8 }, { "Sync", 10 }, { "Stereo", 7 }, { "Returns", 5 } } },
            { EffectType::gate,       20, { { "Vocals", 7 }, { "Drums", 7 }, { "Music", 6 } } },
        };
        return banks;
    }

    const std::vector<BankExpectation>& batch2Banks()
    {
        static const std::vector<BankExpectation> banks {
            { EffectType::saturator,       30, { { "Vocals", 7 }, { "Rhythm", 9 }, { "Music", 9 }, { "Bus", 5 } } },
            { EffectType::softClipper,     20, { { "Drums", 8 }, { "Bass", 4 }, { "Bus", 6 }, { "Texture", 2 } } },
            { EffectType::transientShaper, 20, { { "Drums", 10 }, { "Strings", 6 }, { "Keys", 2 }, { "Bus", 2 } } },
            { EffectType::chorus,          25, { { "Vocals", 7 }, { "Guitar", 7 }, { "Keys", 6 }, { "Texture", 5 } } },
            { EffectType::pitchShift,      20, { { "Doubles", 5 }, { "Intervals", 6 }, { "Octaves", 4 }, { "Shift", 5 } } },
        };
        return banks;
    }

    const std::vector<BankExpectation>& batch3Banks()
    {
        static const std::vector<BankExpectation> banks {
            { EffectType::phaser, 20, { { "Guitar", 7 }, { "Keys", 5 }, { "Rhythm", 4 }, { "Texture", 4 } } },
            { EffectType::filter, 15, { { "Tone", 6 }, { "Space", 4 }, { "Scenes", 5 } } },
        };
        return banks;
    }

    void verifyBanks (const std::vector<BankExpectation>& banks)
    {
        // Global ID set seeded with all Studio EQ preset IDs
        std::set<std::string> globalIds;
        for (const auto& sp : studioEq::presets())
            REQUIRE (globalIds.insert (sp.id).second);

        // Add all existing shared-provider IDs across all 34 effects to verify global uniqueness
        for (auto type : allEffectTypes)
            for (const auto& p : builtInPresets (type))
            {
                INFO ("Global ID uniqueness check: " << p.id);
                REQUIRE (globalIds.insert (p.id).second);
            }

        for (const auto& bank : banks)
        {
            const auto& presets = builtInPresets (bank.type);
            const auto& specs = paramSpecs (bank.type);
            INFO ("Effect: " << displayName (bank.type) << " (" << toString (bank.type) << ")");
            REQUIRE (presets.size() == bank.count);

            std::map<std::string, size_t> groupCounts;
            std::set<std::string> localNames;
            std::set<std::vector<int>> distinctParamVectors;

            for (const auto& p : presets)
            {
                INFO ("Preset: " << p.id << " / " << p.name);
                REQUIRE_FALSE (p.id.empty());
                REQUIRE_FALSE (p.name.empty());
                REQUIRE_FALSE (p.group.empty());
                REQUIRE_FALSE (p.description.empty());
                REQUIRE (p.description.find ("\xe2\x80\x94") == std::string::npos); // no em-dashes
                REQUIRE (localNames.insert (p.name).second);
                ++groupCounts[p.group];

                // Pairing & automatic routing must remain empty on these 14 banks
                REQUIRE (p.pairWith.empty());
                REQUIRE_FALSE (p.sendDb.has_value());
                REQUIRE (p.feedsInto.empty());
                REQUIRE (p.feedsIntoDb == 0.0f);

                // Round-trip via findBuiltInPreset
                EffectType foundType = EffectType::eq;
                const auto* found = findBuiltInPreset (p.id, &foundType);
                REQUIRE (found != nullptr);
                REQUIRE (found == &p);
                REQUIRE (foundType == bank.type);

                // Raw parameter validation BEFORE valuesFor clamping
                if (bank.sparse)
                    REQUIRE ((! p.params.empty() && p.params.size() <= specs.size()));
                else
                    REQUIRE (p.params.size() == specs.size());
                std::set<std::string> seenKeys;
                for (const auto& [key, rawVal] : p.params)
                {
                    INFO ("Param key: " << key << " = " << rawVal);
                    REQUIRE (seenKeys.insert (key).second); // no duplicate keys
                    const int idx = paramIndex (bank.type, key);
                    REQUIRE (idx >= 0);                     // no unknown keys
                    const auto& spec = specs[static_cast<size_t> (idx)];
                    REQUIRE (std::isfinite (rawVal));
                    REQUIRE (rawVal >= spec.min);
                    REQUIRE (rawVal <= spec.max);
                    if (spec.toggle)
                        REQUIRE ((rawVal == 0.0f || rawVal == 1.0f));
                }

                // valuesFor resolution matches raw input in paramSpecs order
                const auto resolved = valuesFor (bank.type, p);
                REQUIRE (resolved.size() == specs.size());
                std::vector<int> quantized;
                quantized.reserve (resolved.size());
                for (const auto& [key, rawVal] : p.params)
                {
                    const int idx = paramIndex (bank.type, key);
                    REQUIRE (resolved[static_cast<size_t> (idx)] == Approx (rawVal).margin (1.0e-6f));
                }
                for (float v : resolved)
                    quantized.push_back (static_cast<int> (std::lround (v * 10000.0f)));
                REQUIRE (distinctParamVectors.insert (quantized).second);

                // Safety invariants
                if (bank.type == EffectType::deEsser)
                    REQUIRE (resolved[static_cast<size_t> (paramIndex (bank.type, "listen"))] == 0.0f);
                if (bank.type == EffectType::saturator || bank.type == EffectType::softClipper)
                    REQUIRE (resolved[static_cast<size_t> (paramIndex (bank.type, "oversample"))] == 1.0f);
                if (p.group == "Returns")
                    REQUIRE (resolved[static_cast<size_t> (paramIndex (bank.type, "mix"))] == 1.0f);
            }

            REQUIRE (groupCounts == bank.groups);
        }
    }

    void verifyRecallAndDspEquivalence (const std::vector<BankExpectation>& banks)
    {
        for (const auto& bank : banks)
        {
            const auto& presets = builtInPresets (bank.type);
            const auto& specs = paramSpecs (bank.type);
            REQUIRE (presets.size() >= 2);

            const auto& presetA = presets.front();
            const auto& presetB = presets.back();
            const auto valsA = valuesFor (bank.type, presetA);
            const auto valsB = valuesFor (bank.type, presetB);

            // Recall A -> B -> A from deliberately altered state
            auto fxRecall = createEffect (bank.type);
            REQUIRE (fxRecall != nullptr);
            for (size_t i = 0; i < specs.size(); ++i)
                fxRecall->setParam (static_cast<int> (i), specs[i].max);
            for (size_t i = 0; i < specs.size(); ++i)
                fxRecall->setParam (static_cast<int> (i), valsA[i]);
            for (size_t i = 0; i < specs.size(); ++i)
                fxRecall->setParam (static_cast<int> (i), valsB[i]);
            for (size_t i = 0; i < specs.size(); ++i)
                fxRecall->setParam (static_cast<int> (i), valsA[i]);
            for (size_t i = 0; i < specs.size(); ++i)
                REQUIRE (fxRecall->param (static_cast<int> (i)) == Approx (valsA[i]).margin (1.0e-6f));

            // DSP equivalence against equivalent manual settings at 44.1 kHz & 48 kHz
            for (double sr : { 44100.0, 48000.0 })
            {
                auto fxPreset = createEffect (bank.type);
                auto fxManual = createEffect (bank.type);
                fxPreset->prepare (sr, 256);
                fxManual->prepare (sr, 256);

                for (size_t i = 0; i < specs.size(); ++i)
                    fxPreset->setParam (static_cast<int> (i), valsB[i]);
                for (const auto& [key, rawVal] : presetB.params)
                    fxManual->setParam (paramIndex (bank.type, key), rawVal);

                REQUIRE (fxPreset->latencySamples() == fxManual->latencySamples());

                const int total = 4096;
                std::vector<float> l1 (static_cast<size_t> (total)), r1 (static_cast<size_t> (total));
                for (int i = 0; i < total; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    const float env = i < 2048 ? 0.35f : 0.0f; // active phrase + tail flush
                    l1[static_cast<size_t> (i)] = env * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t)
                                                                            + 0.3 * std::sin (2.0 * std::numbers::pi * 1320.0 * t));
                    r1[static_cast<size_t> (i)] = env * static_cast<float> (std::cos (2.0 * std::numbers::pi * 330.0 * t)
                                                                            + 0.25 * std::sin (2.0 * std::numbers::pi * 2400.0 * t));
                }
                auto l2 = l1, r2 = r1;

                for (int pos = 0; pos < total; pos += 256)
                {
                    fxPreset->process (l1.data() + pos, r1.data() + pos, 256, nullptr, nullptr, 120.0);
                    fxManual->process (l2.data() + pos, r2.data() + pos, 256, nullptr, nullptr, 120.0);
                }

                for (int i = 0; i < total; ++i)
                {
                    REQUIRE (std::isfinite (l1[static_cast<size_t> (i)]));
                    REQUIRE (std::isfinite (r1[static_cast<size_t> (i)]));
                    REQUIRE (std::abs (l1[static_cast<size_t> (i)]) < 32.0f); // stable feedback
                    REQUIRE (l1[static_cast<size_t> (i)] == l2[static_cast<size_t> (i)]);
                    REQUIRE (r1[static_cast<size_t> (i)] == r2[static_cast<size_t> (i)]);
                }
            }
        }
    }
}

TEST_CASE ("Factory Preset Banks - Batch 1 (230 presets: Limiter, Compressor, EQ, De-esser, Reverb, Delay, Gate)", "[dsp][presets][factoryBanks]")
{
    verifyBanks (batch1Banks());
    verifyRecallAndDspEquivalence (batch1Banks());

    // Specific recall spot-checks from brief
    EffectType foundType = EffectType::eq;
    const auto* defClean = findBuiltInPreset ("mrLimiterDefaultClean", &foundType);
    REQUIRE (defClean != nullptr);
    REQUIRE (foundType == EffectType::limiter);
    const auto defVals = valuesFor (EffectType::limiter, *defClean);
    REQUIRE (defVals[static_cast<size_t> (paramIndex (EffectType::limiter, "ceiling"))] == Approx (-1.0f));
    REQUIRE (defVals[static_cast<size_t> (paramIndex (EffectType::limiter, "gain"))] == Approx (0.0f));
    REQUIRE (defVals[static_cast<size_t> (paramIndex (EffectType::limiter, "release"))] == Approx (60.0f));

    const auto* stress = findBuiltInPreset ("mrLimiterLoudnessStressTest", &foundType);
    REQUIRE (stress != nullptr);
    const auto stressVals = valuesFor (EffectType::limiter, *stress);
    REQUIRE (stressVals[static_cast<size_t> (paramIndex (EffectType::limiter, "ceiling"))] == Approx (-1.0f));
    REQUIRE (stressVals[static_cast<size_t> (paramIndex (EffectType::limiter, "gain"))] == Approx (5.0f));
    REQUIRE (stressVals[static_cast<size_t> (paramIndex (EffectType::limiter, "release"))] == Approx (65.0f));

    // Spec spot-checks: Mr EQ Clear Verse and Mr Delay Slap/Sync mode switching
    const auto* eqClearVerse = findBuiltInPreset ("mrEqClearVerse", &foundType);
    REQUIRE (eqClearVerse != nullptr);
    REQUIRE (foundType == EffectType::eq);
    const auto eqVals = valuesFor (EffectType::eq, *eqClearVerse);
    REQUIRE (eqVals[static_cast<size_t> (paramIndex (EffectType::eq, "midFreq"))] == Approx (290.0f));
    REQUIRE (eqVals[static_cast<size_t> (paramIndex (EffectType::eq, "midGain"))] == Approx (-2.0f));
    REQUIRE (eqVals[static_cast<size_t> (paramIndex (EffectType::eq, "midQ"))] == Approx (1.2f));

    const auto* slap = findBuiltInPreset ("mrDelaySmallClubSlap", &foundType);
    const auto* dotted = findBuiltInPreset ("mrDelayDottedEighthLead", &foundType);
    REQUIRE (slap != nullptr);
    REQUIRE (dotted != nullptr);
    const auto slapVals = valuesFor (EffectType::delay, *slap);
    const auto dottedVals = valuesFor (EffectType::delay, *dotted);
    REQUIRE (slapVals[static_cast<size_t> (paramIndex (EffectType::delay, "sync"))] == Approx (0.0f));
    REQUIRE (slapVals[static_cast<size_t> (paramIndex (EffectType::delay, "freeTime"))] == Approx (78.0f));
    REQUIRE (slapVals[static_cast<size_t> (paramIndex (EffectType::delay, "time"))] == Approx (1.0f));
    REQUIRE (dottedVals[static_cast<size_t> (paramIndex (EffectType::delay, "sync"))] == Approx (1.0f));
    REQUIRE (dottedVals[static_cast<size_t> (paramIndex (EffectType::delay, "time"))] == Approx (0.75f));
    REQUIRE (dottedVals[static_cast<size_t> (paramIndex (EffectType::delay, "freeTime"))] == Approx (250.0f));
}

TEST_CASE ("Factory Preset Banks - Batch 2 (115 presets: Saturator, Soft clipper, Transient shaper, Chorus, Pitch shifter)", "[dsp][presets][factoryBanks]")
{
    verifyBanks (batch2Banks());
    verifyRecallAndDspEquivalence (batch2Banks());
}

TEST_CASE ("Factory Preset Banks - Batch 3 (35 presets: Phaser, Low-pass filter) and full 34-effect coverage", "[dsp][presets][factoryBanks]")
{
    verifyBanks (batch3Banks());
    verifyRecallAndDspEquivalence (batch3Banks());

    // Every built-in effect across all 34 EffectTypes must now expose >= 1 factory preset
    // (33 via shared builtInPresets(type), plus Mr Studio EQ via studioEq::presets()).
    size_t sharedTotal = 0;
    size_t effectsWithPresets = 0;
    std::set<std::string> allGlobalIds;

    for (const auto& sp : studioEq::presets())
        REQUIRE (allGlobalIds.insert (sp.id).second);

    for (auto type : allEffectTypes)
    {
        if (type == EffectType::studioEq)
        {
            REQUIRE (studioEq::presets().size() == 23);
            REQUIRE (builtInPresets (type).empty()); // Studio EQ stays on its dedicated provider
            ++effectsWithPresets;
            continue;
        }

        const auto& bank = builtInPresets (type);
        INFO ("Effect coverage check: " << displayName (type) << " (" << toString (type) << ")");
        REQUIRE (! bank.empty());
        ++effectsWithPresets;
        sharedTotal += bank.size();
        for (const auto& p : bank)
            REQUIRE (allGlobalIds.insert (p.id).second);
    }

    REQUIRE (allEffectTypes.size() == 45);
    REQUIRE (effectsWithPresets == 45);

    // 14 new banks contribute exactly 380 presets (230 + 115 + 35).
    size_t newBanksTotal = 0;
    for (const auto& b : batch1Banks()) newBanksTotal += builtInPresets (b.type).size();
    for (const auto& b : batch2Banks()) newBanksTotal += builtInPresets (b.type).size();
    for (const auto& b : batch3Banks()) newBanksTotal += builtInPresets (b.type).size();
    REQUIRE (newBanksTotal == 380);

    // 45/45 built-in effects covered: 698 shared (521 + 8 Mr MUComp + 8 Mr Di-ODECrush + 12 Mr Compero + 21 Mr OSS + 41 Mr Britie + 45 Mr Machinist + 18 Mr Boss + 24 Mr Fab-pi) + 23 Studio EQ = 721 total.
    REQUIRE (sharedTotal == 698);
    REQUIRE (sharedTotal + studioEq::presets().size() == 721);
    REQUIRE (allGlobalIds.size() == 721);
}

TEST_CASE ("Mr Britie factory preset bank (41 presets) meets all invariants, ASCII hygiene, and DSP equivalence", "[dsp][presets][factoryBanks][britie]")
{
    static const std::vector<BankExpectation> britieBank {
        { EffectType::mrBritie, 41,
          { { "Default", 1 }, { "Vocals", 12 }, { "Drums", 8 }, { "Guitars", 6 }, { "Bass", 4 }, { "Keys", 4 }, { "Bus", 6 } } },
    };
    verifyBanks (britieBank);
    verifyRecallAndDspEquivalence (britieBank);

    const auto& bank = builtInPresets (EffectType::mrBritie);
    REQUIRE (bank.size() == 41);

    // Exact group order in the picker: 1 / 12 / 8 / 6 / 4 / 4 / 6.
    const std::vector<std::pair<std::string, size_t>> expectedOrder {
        { "Default", 1 }, { "Vocals", 12 }, { "Drums", 8 }, { "Guitars", 6 }, { "Bass", 4 }, { "Keys", 4 }, { "Bus", 6 } };
    std::vector<std::pair<std::string, size_t>> seenOrder;
    for (const auto& p : bank)
    {
        if (seenOrder.empty() || seenOrder.back().first != p.group)
            seenOrder.emplace_back (p.group, 0);
        ++seenOrder.back().second;
    }
    CHECK (seenOrder == expectedOrder);

    const auto specs = paramSpecs (EffectType::mrBritie);
    REQUIRE (specs.size() == 34);

    auto isPureAscii = [] (const std::string& s) -> bool
    {
        for (unsigned char c : s)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    };

    std::set<std::string> ids, names;
    std::set<std::vector<float>> vectors;
    for (const auto& p : bank)
    {
        INFO ("Mr Britie preset: " << p.id << " (" << p.name << ")");
        REQUIRE (ids.insert (p.id).second);
        REQUIRE (names.insert (p.name).second);
        REQUIRE (p.id.rfind ("mrBritie", 0) == 0);
        REQUIRE (isPureAscii (p.name));
        REQUIRE (isPureAscii (p.description));
        REQUIRE (isPureAscii (p.group));   // also rules out em-dashes
        // Every row states all 34 parameters, with raw values inside the spec ranges.
        REQUIRE (p.params.size() == 34);
        for (const auto& [pid, value] : p.params)
        {
            const int idx = paramIndex (EffectType::mrBritie, pid);
            REQUIRE (idx >= 0);
            const auto& spec = specs[static_cast<size_t> (idx)];
            REQUIRE (std::isfinite (value));
            REQUIRE (value >= spec.min);
            REQUIRE (value <= spec.max);
        }
        REQUIRE (vectors.insert (valuesFor (EffectType::mrBritie, p)).second);
    }
    CHECK (vectors.size() == 41);

    // Init / Clean is the neutral reset: Direct, Channel and Dynamics out, MIX 100 %, all gains 0.
    EffectType foundType = EffectType::eq;
    const auto* init = findBuiltInPreset ("mrBritieInitClean", &foundType);
    REQUIRE (init != nullptr);
    REQUIRE (foundType == EffectType::mrBritie);
    CHECK (bank.front().id == "mrBritieInitClean");
    const auto iv = valuesFor (EffectType::mrBritie, *init);
    auto at = [&] (const char* id) { return iv[static_cast<size_t> (paramIndex (EffectType::mrBritie, id))]; };
    CHECK (at ("via_preamp") == Approx (0.0f));
    CHECK (at ("ch_in") == Approx (0.0f));
    CHECK (at ("dyn_in") == Approx (0.0f));
    CHECK (at ("dyn_mix") == Approx (1.0f));
    CHECK (at ("dyn_gain") == Approx (0.0f));
    CHECK (at ("ch_trim") == Approx (0.0f));
    CHECK (at ("pre_output") == Approx (0.0f));
    CHECK (at ("ch_gain") == Approx (0.0f));
    CHECK (at ("dyn_ext") == Approx (0.0f));
    CHECK (at ("pre_os") == Approx (0.0f));
    CHECK (at ("ch_os") == Approx (0.0f));
    CHECK (at ("dyn_os") == Approx (0.0f));
    // The effect's own defaults equal Init / Clean.
    REQUIRE (iv.size() == specs.size());
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (iv[i] == Approx (specs[i].defaultValue));
}

TEST_CASE ("Mr Machinist factory preset bank (45 presets) meets all invariants, group breakdown and DSP equivalence", "[dsp][presets][factoryBanks][machinist]")
{
    static const std::vector<BankExpectation> machinistBank {
        { EffectType::mrMachinist, 45,
          { { "Default", 1 }, { "Vocals", 12 }, { "Drums", 8 }, { "Guitars", 6 }, { "Bass", 4 }, { "Keys", 6 }, { "Bus", 4 }, { "Texture", 4 } } },
    };
    verifyBanks (machinistBank);

    // Recall and DSP equivalence for every preset. Each instance owns its own hiss seed (decorrelated by design),
    // so Texture presets are compared on ONE instance after reset(); every musical preset is compared across two.
    {
        const auto& bankRows = builtInPresets (EffectType::mrMachinist);
        const auto& sp = paramSpecs (EffectType::mrMachinist);
        const double sr = 48000.0;
        auto makeInput = [&]
        {
            const int total = 4096;
            std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const float env = i < 2048 ? 0.35f : 0.0f;
                l[static_cast<size_t> (i)] = env * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t) + 0.3 * std::sin (2.0 * std::numbers::pi * 1320.0 * t));
                r[static_cast<size_t> (i)] = env * static_cast<float> (std::cos (2.0 * std::numbers::pi * 330.0 * t) + 0.25 * std::sin (2.0 * std::numbers::pi * 2400.0 * t));
            }
            return std::make_pair (l, r);
        };
        auto renderWith = [&] (Effect& fx)
        {
            auto [l, r] = makeInput();
            for (int pos = 0; pos < 4096; pos += 256)
                fx.process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);
            return std::make_pair (l, r);
        };
        for (const auto& p : bankRows)
        {
            INFO ("Mr Machinist recall: " << p.id);
            const auto vals = valuesFor (EffectType::mrMachinist, p);
            auto viaValues = createEffect (EffectType::mrMachinist);
            auto viaKeys = createEffect (EffectType::mrMachinist);
            viaValues->prepare (sr, 256);
            viaKeys->prepare (sr, 256);
            // Recall from a deliberately altered state.
            for (size_t i = 0; i < sp.size(); ++i)
                viaValues->setParam (static_cast<int> (i), sp[i].max);
            for (size_t i = 0; i < sp.size(); ++i)
                viaValues->setParam (static_cast<int> (i), vals[i]);
            for (const auto& [key, rawVal] : p.params)
                viaKeys->setParam (paramIndex (EffectType::mrMachinist, key), rawVal);
            for (size_t i = 0; i < sp.size(); ++i)
                REQUIRE (viaValues->param (static_cast<int> (i)) == Approx (vals[i]).margin (1.0e-6f));
            REQUIRE (viaValues->latencySamples() == viaKeys->latencySamples());
            viaValues->reset();
            viaKeys->reset();

            if (vals[5] == 0.0f)
            {
                const auto a = renderWith (*viaValues);
                const auto b = renderWith (*viaKeys);
                REQUIRE (a == b);
                for (const float x : a.first)
                    REQUIRE (std::isfinite (x));
            }
            else
            {
                const auto a = renderWith (*viaValues);
                viaValues->reset();
                for (const auto& [key, rawVal] : p.params)
                    viaValues->setParam (paramIndex (EffectType::mrMachinist, key), rawVal);
                const auto b = renderWith (*viaValues);
                REQUIRE (a == b);
                for (const float x : a.first)
                    REQUIRE (std::isfinite (x));
                (void) renderWith (*viaKeys);   // a second instance renders too, with its own hiss
            }
        }
    }

    const auto& bank = builtInPresets (EffectType::mrMachinist);
    REQUIRE (bank.size() == 45);
    CHECK (bank.front().id == "mrMachinistInitClean");

    // Exact group order in the picker: 1 / 12 / 8 / 6 / 4 / 6 / 4 / 4.
    const std::vector<std::pair<std::string, size_t>> expectedOrder {
        { "Default", 1 }, { "Vocals", 12 }, { "Drums", 8 }, { "Guitars", 6 }, { "Bass", 4 }, { "Keys", 6 }, { "Bus", 4 }, { "Texture", 4 } };
    std::vector<std::pair<std::string, size_t>> seenOrder;
    for (const auto& p : bank)
    {
        if (seenOrder.empty() || seenOrder.back().first != p.group)
            seenOrder.emplace_back (p.group, 0);
        ++seenOrder.back().second;
    }
    CHECK (seenOrder == expectedOrder);

    const auto specs = paramSpecs (EffectType::mrMachinist);
    REQUIRE (specs.size() == 7);
    std::set<std::string> ids, names;
    std::set<std::vector<float>> vectors;
    for (const auto& p : bank)
    {
        INFO ("Mr Machinist preset: " << p.id << " (" << p.name << ")");
        REQUIRE (ids.insert (p.id).second);
        REQUIRE (names.insert (p.name).second);
        REQUIRE (p.id.rfind ("mrMachinist", 0) == 0);
        REQUIRE (p.params.size() == 7);
        for (const auto& [pid, value] : p.params)
        {
            const int idx = paramIndex (EffectType::mrMachinist, pid);
            REQUIRE (idx >= 0);
            REQUIRE (std::isfinite (value));
            REQUIRE (value >= specs[static_cast<size_t> (idx)].min);
            REQUIRE (value <= specs[static_cast<size_t> (idx)].max);
        }
        REQUIRE (vectors.insert (valuesFor (EffectType::mrMachinist, p)).second);
    }
    CHECK (vectors.size() == 45);

    EffectType foundType = EffectType::eq;
    const auto* init = findBuiltInPreset ("mrMachinistInitClean", &foundType);
    REQUIRE (init != nullptr);
    CHECK (foundType == EffectType::mrMachinist);
    const auto iv = valuesFor (EffectType::mrMachinist, *init);
    REQUIRE (iv.size() == specs.size());
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (iv[i] == Approx (specs[i].defaultValue));
}

TEST_CASE ("Mr Compero factory preset bank (12 presets) meets all invariants and DSP equivalence", "[dsp][presets][factoryBanks][compero]")
{
    static const std::vector<BankExpectation> comperoBank {
        { EffectType::mrCompero, 12,
          { { "Vocals", 2 }, { "Drums", 2 }, { "Bass", 2 }, { "Mix Bus", 1 },
            { "Mastering", 1 }, { "Parallel", 2 }, { "Color", 1 }, { "Sidechain", 1 } } },
    };
    verifyBanks (comperoBank);
    verifyRecallAndDspEquivalence (comperoBank);

    // Verify all 12 factory presets keep power active (1.0f) and key presets expose exact contracted character.
    for (const auto& p : builtInPresets (EffectType::mrCompero))
    {
        const auto vals = valuesFor (EffectType::mrCompero, p);
        REQUIRE (vals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "power"))] == Approx (1.0f));
    }

    EffectType foundType = EffectType::eq;
    const auto* radio = findBuiltInPreset ("mrComperoVocalRadioChain", &foundType);
    REQUIRE (radio != nullptr);
    REQUIRE (foundType == EffectType::mrCompero);
    const auto radioVals = valuesFor (EffectType::mrCompero, *radio);
    CHECK (radioVals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "s1_fet"))] == Approx (1.0f));
    CHECK (radioVals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "s2_opto"))] == Approx (1.0f));

    const auto* color = findBuiltInPreset ("mrComperoColorBox1to1", &foundType);
    REQUIRE (color != nullptr);
    const auto colorVals = valuesFor (EffectType::mrCompero, *color);
    CHECK (colorVals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "s1_ratio"))] == Approx (1.0f));
    CHECK (colorVals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "s2_ratio"))] == Approx (1.0f));
    CHECK (colorVals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "input_gain"))] == Approx (9.0f));
    CHECK (colorVals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "oversample_4x"))] == Approx (1.0f));

    const auto* sc = findBuiltInPreset ("mrComperoSidechainPump", &foundType);
    REQUIRE (sc != nullptr);
    const auto scVals = valuesFor (EffectType::mrCompero, *sc);
    CHECK (scVals[static_cast<size_t> (paramIndex (EffectType::mrCompero, "s2_ext"))] == Approx (1.0f));
}

TEST_CASE ("Mr OSS factory preset bank (21 presets) meets all invariants, ASCII clean-room hygiene, and DSP equivalence", "[dsp][presets][factoryBanks][oss]")
{
    static const std::vector<BankExpectation> ossBank {
        { EffectType::mrOss, 21,
          { { "Utility", 1 }, { "Vocals", 7 }, { "Drums", 5 }, { "Bass", 2 },
            { "Guitars", 2 }, { "Keys & Synths", 2 }, { "Mix Bus & Color", 2 } } },
    };
    verifyBanks (ossBank);
    verifyRecallAndDspEquivalence (ossBank);

    auto isPureAscii = [] (const std::string& s) -> bool
    {
        for (unsigned char c : s)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    };

    // Every Mr OSS factory preset must keep power active (1.0f) and stay strictly clean-room ASCII
    // (no em-dashes, en-dashes, or non-ASCII glyphs).
    for (const auto& p : builtInPresets (EffectType::mrOss))
    {
        INFO ("Mr OSS preset: " << p.id << " (" << p.name << ")");
        REQUIRE (isPureAscii (p.name));
        REQUIRE (isPureAscii (p.description));
        const auto vals = valuesFor (EffectType::mrOss, p);
        REQUIRE (vals[static_cast<size_t> (paramIndex (EffectType::mrOss, "power"))] == Approx (1.0f));
    }

    EffectType foundType = EffectType::eq;

    const auto* initPreset = findBuiltInPreset ("mrOssInitDefault", &foundType);
    REQUIRE (initPreset != nullptr);
    REQUIRE (foundType == EffectType::mrOss);
    const auto initVals = valuesFor (EffectType::mrOss, *initPreset);
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "input_db"))] == Approx (18.0f));
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "output_db"))] == Approx (0.0f));
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "ratio"))] == Approx (1.0f));
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "attack_ms"))] == Approx (0.6f));
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "release_ms"))] == Approx (160.0f));
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "mix_pct"))] == Approx (1.0f));
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "interstage"))] == Approx (1.0f));
    CHECK (initVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "oversample_4x"))] == Approx (0.0f));

    const auto* deess = findBuiltInPreset ("mrOssVocalDeessHarshness", &foundType);
    REQUIRE (deess != nullptr);
    REQUIRE (foundType == EffectType::mrOss);
    const auto deessVals = valuesFor (EffectType::mrOss, *deess);
    CHECK (deessVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "sc_hpf_hz"))] == Approx (200.0f));
    CHECK (deessVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "sc_mid_freq_hz"))] == Approx (3800.0f));
    CHECK (deessVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "sc_mid_gain_db"))] == Approx (4.0f));
    CHECK (deessVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "sc_hf_db"))] == Approx (-11.0f));
    CHECK (deessVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "interstage"))] == Approx (0.0f));
    CHECK (deessVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "oversample_4x"))] == Approx (1.0f));

    const auto* extDuck = findBuiltInPreset ("mrOssBassExtKickDuck", &foundType);
    REQUIRE (extDuck != nullptr);
    REQUIRE (foundType == EffectType::mrOss);
    const auto extVals = valuesFor (EffectType::mrOss, *extDuck);
    CHECK (extVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "ext_sc"))] == Approx (1.0f));
    CHECK (extVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "ratio"))] == Approx (2.0f));
    CHECK (extVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "input_db"))] == Approx (34.0f));
    CHECK (extVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "oversample_4x"))] == Approx (0.0f));

    const auto* toneBox = findBuiltInPreset ("mrOssToneBoxInterstageWarmth", &foundType);
    REQUIRE (toneBox != nullptr);
    REQUIRE (foundType == EffectType::mrOss);
    const auto toneVals = valuesFor (EffectType::mrOss, *toneBox);
    CHECK (toneVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "input_db"))] == Approx (8.0f));
    CHECK (toneVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "ratio"))] == Approx (0.0f));
    CHECK (toneVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "sc_hpf_hz"))] == Approx (500.0f));
    CHECK (toneVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "sc_mid_gain_db"))] == Approx (-6.0f));
    CHECK (toneVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "interstage"))] == Approx (1.0f));
    CHECK (toneVals[static_cast<size_t> (paramIndex (EffectType::mrOss, "oversample_4x"))] == Approx (1.0f));
}

TEST_CASE ("Mr Boss factory preset bank (18 presets) meets all invariants, group breakdown, recall and DSP equivalence", "[dsp][presets][factoryBanks][boss]")
{
    static const std::vector<BankExpectation> bossBank {
        { EffectType::mrBoss, 18,
          { { "Default", 1 }, { "Vocals", 6 }, { "Drums", 4 }, { "Bass", 2 }, { "Guitars", 3 }, { "Keys", 2 } } },
    };
    verifyBanks (bossBank);
    verifyRecallAndDspEquivalence (bossBank);

    const auto& bank = builtInPresets (EffectType::mrBoss);
    REQUIRE (bank.size() == 18);
    CHECK (bank.front().id == "mrBossInitDefault");

    // Exact group order in the picker: 1 / 6 / 4 / 2 / 3 / 2.
    const std::vector<std::pair<std::string, size_t>> expectedOrder {
        { "Default", 1 }, { "Vocals", 6 }, { "Drums", 4 }, { "Bass", 2 }, { "Guitars", 3 }, { "Keys", 2 } };
    std::vector<std::pair<std::string, size_t>> seenOrder;
    for (const auto& p : bank)
    {
        if (seenOrder.empty() || seenOrder.back().first != p.group)
            seenOrder.emplace_back (p.group, 0);
        ++seenOrder.back().second;
    }
    CHECK (seenOrder == expectedOrder);

    const auto specs = paramSpecs (EffectType::mrBoss);
    REQUIRE (specs.size() == 6);
    std::set<std::string> ids, names;
    std::set<std::vector<float>> vectors;
    for (const auto& p : bank)
    {
        INFO ("Mr Boss preset: " << p.id << " (" << p.name << ")");
        REQUIRE (ids.insert (p.id).second);
        REQUIRE (names.insert (p.name).second);
        REQUIRE (p.id.rfind ("mrBoss", 0) == 0);
        for (const char* text : { p.name.c_str(), p.description.c_str(), p.group.c_str() })
            for (const char* c = text; *c != '\0'; ++c)
                REQUIRE ((static_cast<unsigned char> (*c) >= 0x20 && static_cast<unsigned char> (*c) <= 0x7E));
        REQUIRE (p.params.size() == 6);
        for (const auto& [pid, value] : p.params)
        {
            const int idx = paramIndex (EffectType::mrBoss, pid);
            REQUIRE (idx >= 0);
            REQUIRE (std::isfinite (value));
            REQUIRE (value >= specs[static_cast<size_t> (idx)].min);
            REQUIRE (value <= specs[static_cast<size_t> (idx)].max);
        }
        const auto vals = valuesFor (EffectType::mrBoss, p);
        REQUIRE (vectors.insert (vals).second);
        CHECK (vals[0] == std::round (vals[0]));   // TYPE is a whole voicing index
        CHECK (vals[5] == 1.0f);                   // every preset is Active
    }
    CHECK (vectors.size() == 18);

    // Init - Default equals the effect's own defaults: SILKY, 30 % DRIVE, 100 % MIX, 0 dB OUT, 4x On, Active.
    EffectType foundType = EffectType::eq;
    const auto* init = findBuiltInPreset ("mrBossInitDefault", &foundType);
    REQUIRE (init != nullptr);
    CHECK (foundType == EffectType::mrBoss);
    const auto iv = valuesFor (EffectType::mrBoss, *init);
    REQUIRE (iv.size() == specs.size());
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (iv[i] == Approx (specs[i].defaultValue));

    // Spot check: the lead vocal and drum bus rows use the voicings their names promise.
    const auto* vox = findBuiltInPreset ("mrBossV01LeadVocalSilkyPresence", &foundType);
    REQUIRE (vox != nullptr);
    CHECK (valuesFor (EffectType::mrBoss, *vox)[0] == 3.0f);
    const auto* drums = findBuiltInPreset ("mrBossD01DrumBusCrunchyGlue", &foundType);
    REQUIRE (drums != nullptr);
    CHECK (valuesFor (EffectType::mrBoss, *drums)[0] == 1.0f);
    const auto* kick = findBuiltInPreset ("mrBossD02KickBassyMidWeight", &foundType);
    REQUIRE (kick != nullptr);
    CHECK (valuesFor (EffectType::mrBoss, *kick)[0] == 4.0f);
}

TEST_CASE ("Mr Fab-pi factory preset bank (24 presets) meets all invariants, group breakdown, recall and DSP equivalence", "[dsp][presets][factoryBanks][fabpi]")
{
    static const std::vector<BankExpectation> fabPiBank {
        { EffectType::mrFabPi, 24,
          { { "Default", 1 }, { "Mastering", 6 }, { "Vocals", 6 }, { "Drums", 4 }, { "Bass", 2 }, { "Guitars", 3 }, { "Keys", 2 } }, true },
    };
    verifyBanks (fabPiBank);
    verifyRecallAndDspEquivalence (fabPiBank);

    const auto& bank = builtInPresets (EffectType::mrFabPi);
    REQUIRE (bank.size() == 24);
    CHECK (bank.front().id == "mrFabPiInitDefault");

    // Exact group order in the picker: 1 / 6 / 6 / 4 / 2 / 3 / 2.
    const std::vector<std::pair<std::string, size_t>> expectedOrder {
        { "Default", 1 }, { "Mastering", 6 }, { "Vocals", 6 }, { "Drums", 4 }, { "Bass", 2 }, { "Guitars", 3 }, { "Keys", 2 } };
    std::vector<std::pair<std::string, size_t>> seenOrder;
    for (const auto& p : bank)
    {
        if (seenOrder.empty() || seenOrder.back().first != p.group)
            seenOrder.emplace_back (p.group, 0);
        ++seenOrder.back().second;
    }
    CHECK (seenOrder == expectedOrder);

    const auto& specs = paramSpecs (EffectType::mrFabPi);
    REQUIRE (specs.size() == 454);
    std::set<std::string> ids, names;
    std::set<std::vector<float>> vectors;
    for (const auto& p : bank)
    {
        INFO ("Mr Fab-pi preset: " << p.id << " (" << p.name << ")");
        REQUIRE (ids.insert (p.id).second);
        REQUIRE (names.insert (p.name).second);
        REQUIRE (p.id.rfind ("mrFabPi", 0) == 0);
        for (const char* text : { p.name.c_str(), p.description.c_str(), p.group.c_str() })
            for (const char* c = text; *c != '\0'; ++c)
                REQUIRE ((static_cast<unsigned char> (*c) >= 0x20 && static_cast<unsigned char> (*c) <= 0x7E));
        for (const auto& [pid, value] : p.params)
        {
            const int idx = paramIndex (EffectType::mrFabPi, pid);
            REQUIRE (idx >= 0);
            REQUIRE (std::isfinite (value));
            REQUIRE (value >= specs[static_cast<size_t> (idx)].min);
            REQUIRE (value <= specs[static_cast<size_t> (idx)].max);
        }
        const auto vals = valuesFor (EffectType::mrFabPi, p);
        REQUIRE (vals.size() == specs.size());
        REQUIRE (vectors.insert (vals).second);
        CHECK (vals[static_cast<size_t> (mrFabPi::activeIndex)] == 1.0f);   // every preset is Active
    }
    CHECK (vectors.size() == 24);

    // Init - Default equals the effect's own defaults.
    EffectType foundType = EffectType::eq;
    const auto* init = findBuiltInPreset ("mrFabPiInitDefault", &foundType);
    REQUIRE (init != nullptr);
    CHECK (foundType == EffectType::mrFabPi);
    const auto iv = valuesFor (EffectType::mrFabPi, *init);
    REQUIRE (iv.size() == specs.size());
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (iv[i] == Approx (specs[i].defaultValue));
}