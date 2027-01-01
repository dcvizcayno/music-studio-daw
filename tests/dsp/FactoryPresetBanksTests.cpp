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
            { EffectType::compressor, 53, { { "Vocals", 13 }, { "Drums", 13 }, { "Strings", 9 }, { "Bass", 8 }, { "Bus", 10 } }, true },
            { EffectType::eq,         42, { { "Vocals", 12 }, { "Strings", 8 }, { "Rhythm", 12 }, { "Keys", 4 }, { "Bus", 6 } }, true },
            { EffectType::deEsser,    22, { { "Vocals", 10 }, { "Stacks", 4 }, { "Speech", 2 }, { "Music", 6 } }, true },
            { EffectType::reverb,     40, { { "Vocals", 12 }, { "Rooms", 8 }, { "Music", 12 }, { "Returns", 8 } }, true },
            { EffectType::delay,      30, { { "Slap", 8 }, { "Sync", 10 }, { "Stereo", 7 }, { "Returns", 5 } } },
            { EffectType::gate,       21, { { "Vocals", 7 }, { "Drums", 8 }, { "Music", 6 } } },
        };
        return banks;
    }

    const std::vector<BankExpectation>& batch2Banks()
    {
        static const std::vector<BankExpectation> banks {
            { EffectType::saturator,       30, { { "Vocals", 7 }, { "Rhythm", 9 }, { "Music", 9 }, { "Bus", 5 } } },
            { EffectType::softClipper,     23, { { "Drums", 11 }, { "Bass", 4 }, { "Bus", 6 }, { "Texture", 2 } } },
            { EffectType::transientShaper, 25, { { "Drums", 15 }, { "Strings", 6 }, { "Keys", 2 }, { "Bus", 2 } } },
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

TEST_CASE ("Factory Preset Banks - Batch 1 (242 presets: Limiter, Compressor, EQ, De-esser, Reverb, Delay, Gate)", "[dsp][presets][factoryBanks]")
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
    // Mr Compressor v5.1 legacy 40-preset recall resets all 5 appended extensions to neutral defaults
    const auto* closeLead = findBuiltInPreset ("mrCompressorCloseLead", &foundType);
    REQUIRE (closeLead != nullptr);
    REQUIRE (foundType == EffectType::compressor);
    const auto clVals = valuesFor (EffectType::compressor, *closeLead);
    REQUIRE (clVals.size() == 12u);
    REQUIRE (clVals[static_cast<size_t> (paramIndex (EffectType::compressor, "threshold"))] == Approx (-21.0f));
    REQUIRE (clVals[static_cast<size_t> (paramIndex (EffectType::compressor, "ratio"))] == Approx (2.0f));
    REQUIRE (clVals[static_cast<size_t> (paramIndex (EffectType::compressor, "input"))] == Approx (0.0f));
    REQUIRE (clVals[static_cast<size_t> (paramIndex (EffectType::compressor, "sat"))] == Approx (0.0f));
    REQUIRE (clVals[static_cast<size_t> (paramIndex (EffectType::compressor, "hold"))] == Approx (0.0f));
    REQUIRE (clVals[static_cast<size_t> (paramIndex (EffectType::compressor, "limit"))] == Approx (0.0f));
    REQUIRE (clVals[static_cast<size_t> (paramIndex (EffectType::compressor, "shape"))] == Approx (0.0f));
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
            REQUIRE (studioEq::presets().size() == 153);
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

    REQUIRE (allEffectTypes.size() == 49);
    REQUIRE (effectsWithPresets == 49);

    // 14 new banks contribute exactly 406 presets (392, and 14 for the percussion chains, ADR-0231).
    size_t newBanksTotal = 0;
    for (const auto& b : batch1Banks()) newBanksTotal += builtInPresets (b.type).size();
    for (const auto& b : batch2Banks()) newBanksTotal += builtInPresets (b.type).size();
    for (const auto& b : batch3Banks()) newBanksTotal += builtInPresets (b.type).size();
    REQUIRE (newBanksTotal == 406);

    // 49/49 built-in effects covered: 915 shared (895 - 111 retired Mr. Vocal Studio + 30 Mr Air + 30 Mr ClarAir + 28 compressor goals,
    // ADR-0225, + 43 percussion, ADR-0231) + 153 Studio EQ (23 + 129, ADR-0225, + 1, ADR-0231) = 1068 total.
    REQUIRE (sharedTotal == 915);
    REQUIRE (sharedTotal + studioEq::presets().size() == 1068);
    REQUIRE (allGlobalIds.size() == 1068);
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

TEST_CASE ("Mr Compero factory preset bank (20 presets) meets all invariants and DSP equivalence", "[dsp][presets][factoryBanks][compero]")
{
    static const std::vector<BankExpectation> comperoBank {
        { EffectType::mrCompero, 20,
          { { "Vocals", 3 }, { "Drums", 8 }, { "Bass", 3 }, { "Mix Bus", 1 },
            { "Mastering", 1 }, { "Parallel", 2 }, { "Color", 1 }, { "Sidechain", 1 } } },
    };
    verifyBanks (comperoBank);
    verifyRecallAndDspEquivalence (comperoBank);

    // Verify all 17 factory presets keep power active (1.0f) and key presets expose exact contracted character.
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

TEST_CASE ("Compressor goal presets: punch waits, sustain holds, each says what to aim for (ADR-0225)", "[dsp][presets][factoryBanks][goals]")
{
    // Reduction and loudness were set on real tracks; here, the settings that make a goal what it is.
    auto value = [] (const char* id, const char* param)
    {
        EffectType type = EffectType::eq;
        const auto* p = findBuiltInPreset (id, &type);
        INFO (id);
        REQUIRE (p != nullptr);
        CHECK (p->description.find ("Aim for") != std::string::npos);
        return valuesFor (type, *p)[static_cast<size_t> (paramIndex (type, param))];
    };
    for (const auto* id : { "mrCompressorBassPunch", "mrCompressorAcousticPunch", "mrCompressorElectricPunch",
                            "mrCompressorPianoPunch", "mrCompressorKickPunch" })
    {
        CHECK (value (id, "attack") >= 18.0f);
        CHECK (value (id, "release") <= 130.0f);
    }
    for (const auto* id : { "mrCompressorVocalSustain", "mrCompressorBassSustain", "mrCompressorAcousticSustain",
                            "mrCompressorPianoSustain", "mrCompressorKickSustain", "mrCompressorSnareSustain" })
    {
        CHECK (value (id, "attack") <= 12.0f);
        CHECK (value (id, "release") >= 150.0f);
    }
    CHECK (value ("mrCompressorSnareSmooth", "ratio") == Approx (3.0f));

    // The FET is never slow, so its punch comes from the dry blend.
    for (const auto* id : { "vocalFrontPunch", "electricFrontPunch", "kickFrontPunch", "snareFrontPunch" })
    {
        CHECK (value (id, "attack") == Approx (1.0f));
        CHECK (value (id, "mix") < 0.8f);
    }
    // Mr Compero's are its FET circuit alone, with Stage 2 at rest.
    for (const auto* id : { "mrComperoVocalPunch", "mrComperoBassPunch", "mrComperoKickPunch", "mrComperoSnarePunch", "mrComperoDrumBusFetPunch" })
    {
        CHECK (value (id, "s1_fet") == Approx (1.0f));
        CHECK (value (id, "s1_attack") >= 30.0f);
        for (const auto* off : { "s1_vca", "s1_opto", "s2_vca", "s2_fet", "s2_opto" })
            CHECK (value (id, off) == Approx (0.0f));
    }
    for (const auto* id : { "bassLongNotes", "acousticRing", "electricLongNotes", "keysHeldChords" })
        CHECK (value (id, "limit") == Approx (0.0f));
    CHECK (value ("mrGlueMixBusTogether", "ratio") == Approx (0.0f));
    CHECK (value ("mrGlueMixBusPunch", "release") == Approx (0.0f));
    CHECK (value ("mrMuCompDrumBusGlue", "time_constant") == Approx (0.0f));
}

TEST_CASE ("Mr OSS factory preset bank (22 presets) meets all invariants, ASCII clean-room hygiene, and DSP equivalence", "[dsp][presets][factoryBanks][oss]")
{
    static const std::vector<BankExpectation> ossBank {
        { EffectType::mrOss, 22,
          { { "Utility", 1 }, { "Vocals", 7 }, { "Drums", 6 }, { "Bass", 2 },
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

TEST_CASE ("Mr Boss factory preset bank (23 presets) meets all invariants, group breakdown, recall and DSP equivalence", "[dsp][presets][factoryBanks][boss]")
{
    static const std::vector<BankExpectation> bossBank {
        { EffectType::mrBoss, 23,
          { { "Default", 1 }, { "Vocals", 6 }, { "Drums", 9 }, { "Bass", 2 }, { "Guitars", 3 }, { "Keys", 2 } } },
    };
    verifyBanks (bossBank);
    verifyRecallAndDspEquivalence (bossBank);

    const auto& bank = builtInPresets (EffectType::mrBoss);
    REQUIRE (bank.size() == 23);
    CHECK (bank.front().id == "mrBossInitDefault");

    // Exact group order in the picker: 1 / 6 / 9 / 2 / 3 / 2.
    const std::vector<std::pair<std::string, size_t>> expectedOrder {
        { "Default", 1 }, { "Vocals", 6 }, { "Drums", 9 }, { "Bass", 2 }, { "Guitars", 3 }, { "Keys", 2 } };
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
    CHECK (vectors.size() == 23);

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

namespace
{
    /** One Mr. Soother recipe as written in the implementation brief (section 7). */
    struct SootherRow
    {
        const char* code;
        const char* name;
        float lowHz, highHz, target1, target2, depth, detail, attackMs, releaseMs, maxCutDb, mix;
        int stereoMode;   // 0 L/R, 1 M/S
        float link;
        int mode;         // 0 Soft, 1 Hard
        char tilt;        // N, V, B or G
    };

    const std::vector<SootherRow>& sootherRows()
    {
        static const std::vector<SootherRow> rows {
            { "R01", "Mic edge",            250, 15000, 4800, 7200, 44, 68,  9, 105, 4.0f,  92, 0, 100, 0, 'V' },
            { "R02", "Piano balance",       170, 14500, 1150, 2350, 26, 36, 28, 185, 2.0f,  86, 1,   0, 0, 'N' },
            { "R03", "Crash rings",        3100, 17000, 6500, 10500, 55, 94,  4,  95, 6.0f,  95, 0,   0, 0, 'N' },
            { "R04", "Close acoustic body",  58,   390,  145,  220, 47, 60, 19, 235, 5.0f,  97, 0,   0, 0, 'B' },
            { "R05", "Violin bow edge",    1650, 15000, 5800, 8400, 37, 54, 12, 175, 3.0f,  92, 0, 100, 0, 'N' },
            { "R06", "Space for lead",      270,  5200, 1150, 2600, 46, 24,  5, 112, 3.0f,  90, 1,   0, 1, 'N' },
            { "R07", "Four guitar wall",     72,  4800,  140, 2000, 53, 72, 10, 120, 5.0f,  94, 0,   0, 0, 'G' },
            { "R08", "Kick pocket",          32,   240,   68,  125, 64, 12,  3, 205, 6.0f, 100, 0, 100, 1, 'B' },
            { "R09", "Lead pick control",   600,  8300, 2800, 4050, 39, 51,  7, 100, 3.5f,  91, 0,   0, 0, 'N' },
            { "R10", "Kit polish",         1000, 12300, 3300, 5800, 28, 74, 15, 115, 2.0f,  80, 0,  50, 0, 'N' },
            { "R11", "Upright even notes",   35,   220,   78,  135, 45, 76, 21, 285, 4.0f,  96, 0, 100, 0, 'B' },
            { "V01", "Lead close verse",    145,  5300,  310, 2450, 28, 48, 15, 150, 2.5f,  85, 0, 100, 0, 'V' },
            { "V02", "Lead belted chorus", 1100, 11200, 2950, 6100, 49, 71,  6, 112, 4.0f,  94, 0, 100, 0, 'V' },
            { "V03", "Backing blend",      1150, 14000, 3400, 8000, 37, 43, 10, 156, 3.0f,  88, 0,  80, 0, 'N' },
            { "V04", "Upper harmony",      1950, 14600, 4600, 9050, 35, 66,  8, 133, 3.0f,  90, 0,  85, 0, 'V' },
            { "V05", "Lower harmony",       125,  2800,  285,  850, 30, 54, 24, 176, 3.0f,  88, 0,  90, 0, 'B' },
            { "V06", "Wide double",         900, 12000, 2540, 6400, 32, 61,  9, 122, 2.5f,  85, 0,  65, 0, 'N' },
            { "V07", "Choir hall",          220, 13000,  540, 3850, 24, 40, 32, 245, 2.0f,  76, 1,  85, 0, 'V' },
            { "V08", "Rap consonants",     2100, 13400, 4250, 7650, 47, 80,  3,  66, 4.0f,  92, 0, 100, 1, 'V' },
            { "V09", "Stack bus",           450,  9800, 1450, 5300, 25, 47, 18, 160, 2.0f,  78, 0, 100, 0, 'N' },
            { "D01", "Kick shell",           46,   570,   88,  310, 41, 69, 22, 150, 4.0f,  90, 0, 100, 0, 'B' },
            { "D02", "Snare overtone",      320,  4600,  820, 1670, 52, 88, 12, 108, 5.0f,  94, 0, 100, 0, 'N' },
            { "D03", "Tom decay",            62,   720,  138,  380, 44, 76, 24, 197, 4.0f,  92, 0,  65, 0, 'B' },
            { "D04", "Hi-hat ticks",       4800, 16500, 7900, 11200, 33, 70,  4,  78, 3.0f,  84, 0,  72, 0, 'N' },
            { "D05", "Overhead wash",      2300, 15200, 5200, 9250, 35, 57, 14, 143, 3.0f,  82, 0,  84, 0, 'N' },
            { "D06", "Room bite",           380, 10200,  690, 3500, 32, 44, 20, 190, 3.0f,  81, 1,  65, 0, 'N' },
            { "G01", "Fingerstyle wood",     75,   950,  168,  390, 29, 65, 21, 221, 3.0f,  85, 0, 100, 0, 'B' },
            { "G02", "Bright strumming",   1450, 12200, 3500, 6850, 32, 56, 13, 110, 2.5f,  86, 0,  90, 0, 'N' },
            { "G03", "Clean electric chime", 1050, 10900, 2460, 4830, 30, 58, 11, 105, 3.0f,  87, 0,  88, 0, 'N' },
            { "G04", "Gain stack fizz",    2600, 14100, 4400, 8200, 46, 78,  8, 126, 4.0f,  95, 0,  72, 0, 'N' },
            { "G05", "Resonant cabinet",     80,  2400,  187, 1320, 42, 73, 18, 177, 4.0f,  89, 0, 100, 0, 'G' },
            { "K01", "Felt piano",          120,  3500,  280, 1170, 23, 46, 34, 252, 2.0f,  80, 0, 100, 0, 'B' },
            { "K02", "Electric piano tine", 800, 10000, 2400, 5100, 36, 64, 10, 143, 3.0f,  88, 0,  75, 0, 'N' },
            { "K03", "Synth lead",         1300, 14800, 3100, 7100, 38, 72,  5,  85, 4.0f,  90, 0, 100, 0, 'N' },
            { "K04", "Pad behind chorus",   280,  8400,  610, 2240, 25, 32, 40, 265, 2.0f,  74, 1,  60, 0, 'N' },
            { "B01", "Picked electric",     480,  6100, 1200, 2850, 39, 68, 11, 126, 3.0f,  91, 0, 100, 0, 'N' },
            { "B02", "Synth sub notes",      28,   180,   53,   97, 35, 60, 32, 310, 3.0f,  88, 0, 100, 0, 'B' },
            { "B03", "Fingered DI",          50,   560,  107,  226, 34, 62, 25, 206, 3.0f,  90, 0, 100, 0, 'B' },
            { "M01", "Transparent finish",  180, 16000, 2650, 8100, 15, 64, 25, 214, 1.2f,  75, 0, 100, 0, 'N' },
            { "M02", "Low-mid balance",      65,   620,  172,  330, 19, 48, 42, 290, 1.5f,  78, 0, 100, 0, 'B' },
            { "M03", "Bright mix guard",   2000, 17800, 4500, 10700, 17, 73, 13, 166, 1.5f,  72, 0, 100, 0, 'N' },
            { "M04", "Side polish",         650, 15400, 3210, 8900, 14, 60, 29, 232, 1.0f,  70, 1,   0, 0, 'N' },
            { "M05", "Bus glue companion",  260, 12500,  730, 3600, 13, 42, 35, 255, 1.0f,  68, 0, 100, 0, 'N' },
            { "I00", "Clean reference",      20, 20000,  520, 4100,  0, 50, 15, 150, 3.0f, 100, 0, 100, 0, 'N' },
        };
        return rows;
    }
}

TEST_CASE ("Mr. Soother factory preset bank (44 presets) follows the section 7 rules, meets all invariants and recalls cleanly", "[dsp][presets][factoryBanks][soother]")
{
    const auto& specs = paramSpecs (EffectType::mrSoother);
    REQUIRE (specs.size() == 80);
    const auto& bank = builtInPresets (EffectType::mrSoother);
    REQUIRE (bank.size() == 44);
    REQUIRE (sootherRows().size() == 44);

    // The generic invariants (unique ids/names, ranges, round trip, recall, DSP equivalence at 44.1 and 48 kHz).
    std::map<std::string, size_t> groups;
    for (const auto& p : bank)
        ++groups[p.group];
    REQUIRE (groups.size() >= 7);   // Vocals, Drums, Guitars, Keys, Bass, Mastering, Utility (and the reference scenarios)
    const std::vector<BankExpectation> sootherBank { { EffectType::mrSoother, 44, groups, true } };
    verifyBanks (sootherBank);
    verifyRecallAndDspEquivalence (sootherBank);

    auto at = [&] (const std::vector<float>& values, const char* id) { return values[static_cast<size_t> (paramIndex (EffectType::mrSoother, id))]; };
    auto bandAt = [&] (const std::vector<float>& values, int band, const char* suffix)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "b%02d_%s", band, suffix);
        return at (values, buf);
    };

    std::set<std::string> ids;
    for (const auto& row : sootherRows())
    {
        const std::string id = std::string ("mrSoother") + row.code;
        INFO (id);
        EffectType foundType = EffectType::eq;
        const auto* preset = findBuiltInPreset (id, &foundType);
        REQUIRE (preset != nullptr);
        CHECK (foundType == EffectType::mrSoother);
        CHECK (ids.insert (id).second);
        CHECK (preset->name.find (row.name) != std::string::npos);
        CHECK_FALSE (preset->group.empty());
        const auto v = valuesFor (EffectType::mrSoother, *preset);
        REQUIRE (v.size() == 80);

        const float detail = row.detail;
        CHECK (at (v, "mode") == Approx (static_cast<float> (row.mode)));
        CHECK (at (v, "depth") == Approx (row.depth).margin (1.0e-3));
        CHECK (at (v, "detail") == Approx (detail).margin (1.0e-3));
        CHECK (at (v, "attackMs") == Approx (row.attackMs).margin (1.0e-3));
        CHECK (at (v, "releaseMs") == Approx (row.releaseMs).margin (1.0e-3));
        CHECK (at (v, "lowHz") == Approx (row.lowHz).margin (1.0e-2));
        CHECK (at (v, "highHz") == Approx (row.highHz).margin (1.0e-2));
        CHECK (at (v, "stereoMode") == Approx (static_cast<float> (row.stereoMode)));
        CHECK (at (v, "link") == Approx (row.link).margin (1.0e-3));
        CHECK (at (v, "maxCutDb") == Approx (row.maxCutDb).margin (1.0e-3));
        CHECK (at (v, "mix") == Approx (row.mix).margin (1.0e-3));
        CHECK (at (v, "wetTrimDb") == Approx (0.0f).margin (1.0e-6));   // both trims default to unity
        CHECK (at (v, "outDb") == Approx (0.0f).margin (1.0e-6));
        CHECK (at (v, "phase") == 0.0f);          // Minimum phase unless the user chooses Linear
        CHECK (at (v, "lowLatency") == 0.0f);     // tracking is off unless explicitly selected

        // Key request and focus: only R06 (external, Mid focus), R08 (external, even) and M04 (internal, Side focus).
        const bool external = std::string (row.code) == "R06" || std::string (row.code) == "R08";
        CHECK (at (v, "keyMode") == (external ? 1.0f : 0.0f));
        const float focus = std::string (row.code) == "R06" ? -100.0f : std::string (row.code) == "M04" ? 100.0f : 0.0f;
        CHECK (at (v, "focus") == Approx (focus));

        // Quality: High at Detail >= 70 or a window edge under 80 Hz; the five M entries use Ultra.
        float quality = (detail >= 70.0f || row.lowHz < 80.0f) ? 1.0f : 0.0f;
        if (row.code[0] == 'M')
            quality = 2.0f;
        CHECK (at (v, "quality") == quality);

        // Tilt vectors N, V, B, G.
        float t[6] { 0, 0, 0, 0, 0, 0 };   // detail lo/hi, attack lo/hi, release lo/hi
        if (row.tilt == 'V') { const float a[6] { -18, 20, 0.5f, -0.5f, 0.4f, -0.4f }; std::copy (a, a + 6, t); }
        if (row.tilt == 'B') { const float a[6] { -8, 0, 0.6f, 0.0f, 0.65f, 0.0f };   std::copy (a, a + 6, t); }
        if (row.tilt == 'G') { const float a[6] { -12, 15, 1.0f, -0.6f, 0.8f, -0.3f }; std::copy (a, a + 6, t); }
        CHECK (at (v, "tiltDetailLo") == Approx (t[0]).margin (1.0e-4));
        CHECK (at (v, "tiltDetailHi") == Approx (t[1]).margin (1.0e-4));
        CHECK (at (v, "tiltAttackLo") == Approx (t[2]).margin (1.0e-4));
        CHECK (at (v, "tiltAttackHi") == Approx (t[3]).margin (1.0e-4));
        CHECK (at (v, "tiltReleaseLo") == Approx (t[4]).margin (1.0e-4));
        CHECK (at (v, "tiltReleaseHi") == Approx (t[5]).margin (1.0e-4));

        // Bands: slot 01 +5 dB, slot 02 +3 dB, Q 3 / 4 at Detail >= 70 else 1.35 / 1.7, both bells enabled and centred.
        const bool sharp = detail >= 70.0f;
        CHECK (bandAt (v, 1, "enabled") == 1.0f);
        CHECK (bandAt (v, 2, "enabled") == 1.0f);
        CHECK (bandAt (v, 1, "shape") == 0.0f);
        CHECK (bandAt (v, 2, "shape") == 0.0f);
        CHECK (bandAt (v, 1, "freq") == Approx (row.target1).margin (1.0e-2));
        CHECK (bandAt (v, 2, "freq") == Approx (row.target2).margin (1.0e-2));
        CHECK (bandAt (v, 1, "sens") == Approx (5.0f).margin (1.0e-4));
        CHECK (bandAt (v, 2, "sens") == Approx (3.0f).margin (1.0e-4));
        CHECK (bandAt (v, 1, "q") == Approx (sharp ? 3.0f : 1.35f).margin (1.0e-4));
        CHECK (bandAt (v, 2, "q") == Approx (sharp ? 4.0f : 1.7f).margin (1.0e-4));
        CHECK (bandAt (v, 1, "slope") == Approx (12.0f));
        CHECK (bandAt (v, 2, "slope") == Approx (12.0f));
        CHECK (bandAt (v, 1, "focus") == 0.0f);
        CHECK (bandAt (v, 2, "focus") == 0.0f);
        for (int b = 3; b <= 8; ++b)
        {
            INFO ("slot " << b);
            CHECK (bandAt (v, b, "enabled") == 0.0f);
            CHECK (bandAt (v, b, "shape") == 0.0f);
            CHECK (bandAt (v, b, "freq") == Approx (1000.0f));
            CHECK (bandAt (v, b, "sens") == Approx (0.0f).margin (1.0e-6));
            CHECK (bandAt (v, b, "q") == Approx (1.0f));
            CHECK (bandAt (v, b, "slope") == Approx (12.0f));
            CHECK (bandAt (v, b, "focus") == 0.0f);
        }

        // No pairing, routing or key track is ever stored in a factory sound.
        CHECK (preset->pairWith.empty());
        CHECK_FALSE (preset->sendDb.has_value());
        CHECK (preset->feedsInto.empty());
    }
    CHECK (ids.size() == 44);
    CHECK (bank.size() == ids.size());

    // I00 is transparent at zero Depth whatever the stored band positions are.
    const auto* clean = findBuiltInPreset ("mrSootherI00");
    REQUIRE (clean != nullptr);
    CHECK (at (valuesFor (EffectType::mrSoother, *clean), "depth") == 0.0f);

    // Group membership follows the prefix: every Vx, Dx, Gx, Kx, Bx and Mx sound sits in one group per prefix.
    std::map<char, std::set<std::string>> groupsByPrefix;
    for (const auto& p : bank)
        groupsByPrefix[p.id[std::string ("mrSoother").size()]].insert (p.group);
    for (const char prefix : { 'V', 'D', 'G', 'K', 'B', 'M', 'I' })
    {
        INFO (std::string (1, prefix));
        CHECK (groupsByPrefix[prefix].size() == 1);
    }

    // Defaults of a fresh insert match R01 so a new Mr. Soother starts ready.
    const auto* r01 = findBuiltInPreset ("mrSootherR01");
    REQUIRE (r01 != nullptr);
    const auto r01v = valuesFor (EffectType::mrSoother, *r01);
    for (size_t i = 0; i < specs.size(); ++i)
    {
        INFO (specs[i].id);
        CHECK (specs[i].defaultValue == Approx (r01v[i]).margin (1.0e-4));
    }
}

TEST_CASE ("Built-in Mr. Vocal Studio is retired from active effects and factory presets while other vocal effects stay intact",
           "[dsp][presets][factoryBanks][retired]")
{
    CHECK (allEffectTypes.size() == 49);
    CHECK_FALSE (effectTypeFromString ("mrVocalStudio").has_value());
    CHECK_FALSE (effectTypeFromString ("mr_vocal_studio").has_value());
    CHECK_FALSE (effectTypeFromString ("native:mr_vocal_studio").has_value());

    CHECK (isRetiredNativeEffectId ("mrVocalStudio"));
    CHECK (isRetiredNativeEffectId ("mr_vocal_studio"));
    CHECK (isRetiredNativeEffectId ("native:mr_vocal_studio"));
    // Never match display names or external plugin types as retired native IDs.
    CHECK_FALSE (isRetiredNativeEffectId ("Mr. Vocal Studio"));
    CHECK_FALSE (isRetiredNativeEffectId ("Mr Vocal Studio"));
    CHECK_FALSE (isRetiredNativeEffectId ("plugin"));
    CHECK_FALSE (isRetiredNativeEffectId ("mrAutoPitch"));
    CHECK_FALSE (isRetiredNativeEffectId ("mrVocalRider"));
    CHECK_FALSE (isRetiredNativeEffectId ("mrSoother"));

    CHECK (std::string (retiredNativeEffectLabel ("mrVocalStudio")) == "Mr. Vocal Studio (legacy built-in, unavailable)");
    CHECK (retiredNativeEffectLabel ("Mr. Vocal Studio") == nullptr);

    // No retired native Mr. Vocal Studio factory presets remain in the DAW bank.
    CHECK (findBuiltInPreset ("mrVocalStudioInit") == nullptr);
    CHECK (findBuiltInPreset ("mrVocalStudioV01") == nullptr);
    CHECK (findBuiltInPreset ("mrVocalStudioV83") == nullptr);
    CHECK (findBuiltInPreset ("mrVocalStudioI01") == nullptr);

    // Stable numeric enum values of remaining effects (including mrLovendor = 47) are preserved.
    CHECK (static_cast<int> (EffectType::mrSoother) == 45);
    CHECK (static_cast<int> (EffectType::mrLovendor) == 47);
    CHECK (static_cast<int> (EffectType::mrAir) == 48);
    CHECK (static_cast<int> (EffectType::mrClarAir) == 49);

    // Other vocal effects remain active and registered.
    for (const auto type : { EffectType::mrAutoPitch, EffectType::mrVocalRider, EffectType::mrSoother, EffectType::deEsser })
    {
        CHECK (std::find (allEffectTypes.begin(), allEffectTypes.end(), type) != allEffectTypes.end());
        CHECK (createEffect (type) != nullptr);
        CHECK_FALSE (builtInPresets (type).empty());
    }
}

TEST_CASE ("Mr Lovendor factory preset bank (42 presets) meets all invariants, group breakdown, ASCII hygiene and DSP equivalence",
           "[dsp][presets][factoryBanks][lovendor]")
{
    static const std::vector<BankExpectation> lovendorBank {
        { EffectType::mrLovendor, 42,
          { { "Default", 2 }, { "Vocals", 10 }, { "Drums", 8 }, { "Bass", 6 },
            { "Guitars", 6 }, { "Keys and synths", 6 }, { "Ensembles and buses", 4 } } },
    };
    verifyBanks (lovendorBank);
    verifyRecallAndDspEquivalence (lovendorBank);

    const auto& bank = builtInPresets (EffectType::mrLovendor);
    const auto& specs = paramSpecs (EffectType::mrLovendor);
    REQUIRE (bank.size() == 42);
    REQUIRE (specs.size() == 8);
    CHECK (bank.front().id == "mrLovendorI00");
    CHECK (bank.back().id == "mrLovendorM04");

    const std::vector<std::pair<std::string, size_t>> expectedOrder {
        { "Default", 2 }, { "Vocals", 10 }, { "Drums", 8 }, { "Bass", 6 },
        { "Guitars", 6 }, { "Keys and synths", 6 }, { "Ensembles and buses", 4 } };
    std::vector<std::pair<std::string, size_t>> seenOrder;
    for (const auto& p : bank)
    {
        if (seenOrder.empty() || seenOrder.back().first != p.group)
            seenOrder.emplace_back (p.group, 0);
        ++seenOrder.back().second;
    }
    CHECK (seenOrder == expectedOrder);

    auto isPureAscii = [] (const std::string& s) -> bool
    {
        for (const unsigned char c : s)
            if (c < 0x20 || c > 0x7E)
                return false;
        return true;
    };

    for (const auto& p : bank)
    {
        INFO (p.id << " / " << p.name);
        CHECK (p.id.rfind ("mrLovendor", 0) == 0);
        CHECK (isPureAscii (p.id));
        CHECK (isPureAscii (p.name));
        CHECK (isPureAscii (p.group));
        CHECK (isPureAscii (p.description));
        CHECK (p.params.size() == 8);
    }

    // I00 matches fresh-insert defaults; I01 disables both branches at unity.
    EffectType foundType = EffectType::eq;
    const auto* i00 = findBuiltInPreset ("mrLovendorI00", &foundType);
    REQUIRE (i00 != nullptr);
    CHECK (foundType == EffectType::mrLovendor);
    const auto v00 = valuesFor (EffectType::mrLovendor, *i00);
    for (size_t i = 0; i < specs.size(); ++i)
        CHECK (v00[i] == Approx (specs[i].defaultValue).margin (1.0e-5f));

    const auto* i01 = findBuiltInPreset ("mrLovendorI01", &foundType);
    REQUIRE (i01 != nullptr);
    const auto v01 = valuesFor (EffectType::mrLovendor, *i01);
    CHECK (v01[static_cast<size_t> (paramIndex (EffectType::mrLovendor, "diPower"))] == Approx (0.0f));
    CHECK (v01[static_cast<size_t> (paramIndex (EffectType::mrLovendor, "ndPower"))] == Approx (0.0f));
    CHECK (v01[static_cast<size_t> (paramIndex (EffectType::mrLovendor, "masterVolume"))] == Approx (0.0f));
}
