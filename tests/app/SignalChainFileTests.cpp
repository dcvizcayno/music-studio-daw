#include "SignalChainFile.h"

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/model/Project.h>
#include <ms/model/Roles.h>

#include <algorithm>

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ms;

TEST_CASE ("The built-in signal chains file reads with no problems and covers the roles", "[chains]")
{
    model::chains::ChainSet set;
    const auto problems = app::signalChains::parse (app::signalChains::builtInText(), set);
    INFO (problems.joinIntoString ("\n"));
    CHECK (problems.isEmpty());
    for (const auto* bus : { "vocals", "drums", "instrumentsAudio", "instrumentsMidi" })
        CHECK (set.bus (bus) != nullptr);
    for (const auto* role : { "leadVocal", "kick", "snare", "toms", "hiHat", "openHat", "cymbals", "ride", "percussion", "drumBus",
                              "piano", "acousticGuitar", "electricGuitar", "bass", "synthLead", "pad", "synthBass" })
    {
        INFO (role);
        const auto* chain = set.chainFor (role);
        REQUIRE (chain != nullptr);
        CHECK_FALSE (chain->inserts.empty());
        CHECK_FALSE (chain->bus.empty());
    }
    CHECK (app::signalChains::builtIn().chains.size() == set.chains.size());
}

TEST_CASE ("A user's signal chains file keeps what is valid and lists the rest", "[chains]")
{
    model::chains::ChainSet set;
    const auto problems = app::signalChains::parse (R"({
        "buses": [ { "id": "vocals", "name": "Vox bus" } ],
        "chains": [
            { "role": "leadVocal", "bus": "vocals", "inserts": [
                { "effect": "studioEq", "params": { "lowCut": 100 } },
                { "effect": "fuzzbox" },
                { "effect": "compressor", "params": { "ratio": 500 } },
                { "effect": "compressor", "params": { "nope": 1 } },
                { "effect": "deEsser", "plugin": "Some De-esser" } ],
              "sends": [ { "bus": "Reverb bus", "levelDb": -15 } ] },
            { "role": "kazoo" },
            { "role": "kick", "bus": "drums" } ] })", set);
    CHECK (problems.size() == 5);   // fuzzbox, ratio range, unknown setting, kazoo, no drums bus
    REQUIRE (set.chains.size() == 2);
    const auto* vocal = set.chainFor ("leadVocal");
    REQUIRE (vocal != nullptr);
    REQUIRE (vocal->inserts.size() == 2);
    CHECK (vocal->inserts[1].plugin == "Some De-esser");
    CHECK (vocal->sends.size() == 1);
    CHECK (set.chainFor ("kick")->bus.empty());   // its bus did not exist: stays on the master

    model::chains::ChainSet broken;
    CHECK (app::signalChains::parse ("{ not json", broken).size() == 1);
    CHECK (broken.chains.empty());
}

TEST_CASE ("The user's copy is written once and preferred when present", "[chains]")
{
    const auto folder = juce::File::createTempFile ("chains");
    juce::StringArray problems;
    CHECK (app::signalChains::load (folder, problems).chains.size() == app::signalChains::builtIn().chains.size());
    const auto file = app::signalChains::ensureUserFile (folder);
    CHECK (file.existsAsFile());
    (void) file.replaceWithText (R"({ "chains": [ { "role": "kick", "inserts": [ { "effect": "gate" } ] } ] })");
    (void) app::signalChains::ensureUserFile (folder);   // never overwrites
    const auto set = app::signalChains::load (folder, problems);
    CHECK (problems.isEmpty());
    CHECK (set.chains.size() == 1);
    (void) folder.deleteRecursively();
}

TEST_CASE ("Signal chains edited in the app save and read back the same", "[chains]")
{
    auto set = app::signalChains::builtIn();
    REQUIRE_FALSE (set.chains.empty());
    auto& first = set.chains.front();
    model::chains::Step step;
    step.effect = "deEsser";
    step.label = "Added in the app";
    step.bypassed = true;
    first.inserts.push_back (step);

    model::chains::ChainSet back;
    const auto problems = app::signalChains::parse (app::signalChains::toJson (set), back);
    INFO (problems.joinIntoString ("\n"));
    CHECK (problems.isEmpty());
    REQUIRE (back.chains.size() == set.chains.size());
    REQUIRE (back.buses.size() == set.buses.size());
    for (size_t i = 0; i < set.chains.size(); ++i)
    {
        const auto& a = set.chains[i];
        const auto& b = back.chains[i];
        INFO (a.role);
        CHECK (a.role == b.role);
        CHECK (a.bus == b.bus);
        CHECK (a.mono == b.mono);
        CHECK (std::abs (a.pan - b.pan) < 0.001f);
        CHECK (std::abs (a.trimTargetDb - b.trimTargetDb) < 0.05f);
        REQUIRE (a.inserts.size() == b.inserts.size());
        for (size_t k = 0; k < a.inserts.size(); ++k)
        {
            CHECK (a.inserts[k].effect == b.inserts[k].effect);
            CHECK (a.inserts[k].label == b.inserts[k].label);
            CHECK (a.inserts[k].plugin == b.inserts[k].plugin);
            CHECK (a.inserts[k].bypassed == b.inserts[k].bypassed);
            CHECK (a.inserts[k].params.size() == b.inserts[k].params.size());
        }
        REQUIRE (a.sends.size() == b.sends.size());
        for (size_t k = 0; k < a.sends.size(); ++k)
        {
            CHECK (a.sends[k].bus == b.sends[k].bus);
            CHECK (a.sends[k].returnId == b.sends[k].returnId);   // returns and throws (ADR-0103) survive editing
            CHECK (a.sends[k].isThrow == b.sends[k].isThrow);
            CHECK (std::abs (a.sends[k].levelDb - b.sends[k].levelDb) < 0.05f);
        }
    }
    CHECK (back.chains.front().inserts.back().label == "Added in the app");

    const auto folder = juce::File::createTempFile ("ms-chains");
    REQUIRE (app::signalChains::saveUserFile (folder, set).wasOk());
    juce::StringArray loadProblems;
    const auto loaded = app::signalChains::load (folder, loadProblems);
    CHECK (loadProblems.isEmpty());
    CHECK (loaded.chains.front().inserts.size() == first.inserts.size());
    folder.deleteRecursively();
}

TEST_CASE ("Chains can use built-in presets and send to returns", "[chains][returns]")
{
    const auto& set = app::signalChains::builtIn();
    CHECK (set.returns.size() == 19);   // every Space and Echo preset
    const auto* plate = set.returnSpec ("vocalLeadPlate");
    REQUIRE (plate != nullptr);
    CHECK (plate->name == "Lead vocal plate");
    CHECK (plate->inserts.at (0).effect == "spaceReverb");
    CHECK (plate->inserts.at (0).params.at ("mix") == 1.0f);
    const auto* groove = set.returnSpec ("vocalEighthGroove");
    REQUIRE (groove != nullptr);
    CHECK (groove->feedsInto == "vocalLeadPlate");

    const auto* vocal = set.chainFor ("leadVocal");
    REQUIRE (vocal != nullptr);
    const auto fet = std::find_if (vocal->inserts.begin(), vocal->inserts.end(), [] (const auto& s) { return s.effect == "fetCompressor"; });
    REQUIRE (fet != vocal->inserts.end());
    CHECK (fet->params.at ("ratio") == 4.0f);       // from the vocalLeadCatch preset
    CHECK (fet->params.size() == dsp::paramSpecs (dsp::EffectType::fetCompressor).size());
    REQUIRE (vocal->sends.size() == 3);
    CHECK (vocal->sends[0].returnId == "vocalLeadPlate");
    CHECK (vocal->sends[0].levelDb == -14.0f);       // the preset's own send level
    CHECK_FALSE (vocal->sends[0].isThrow);
    CHECK (vocal->sends[2].isThrow);

    model::chains::ChainSet user;
    const auto problems = app::signalChains::parse (R"({ "chains": [
        { "role": "leadVocal", "inserts": [ { "effect": "fetCompressor", "preset": "vocalLeadCatch", "params": { "ratio": 8 } },
                                            { "effect": "compressor", "preset": "vocalLeadCatch" } ],
          "sends": [ { "return": "nope" }, { "return": "snareDubThrow" }, { "return": "padWideHall", "levelDb": -9 } ] } ] })", user);
    CHECK (problems.size() == 2);   // the preset of another effect, the unknown return
    REQUIRE (user.chains.size() == 1);
    REQUIRE (user.chains[0].inserts.size() == 1);
    CHECK (user.chains[0].inserts[0].params.at ("ratio") == 8.0f);
    REQUIRE (user.chains[0].sends.size() == 2);
    CHECK (user.chains[0].sends[0].isThrow);         // a throw preset has no send level
    CHECK (user.chains[0].sends[1].levelDb == -9.0f);
}

TEST_CASE ("Built-in signal chains expose optional bypassed Mr Compero hooks without altering active defaults", "[chains][compero]")
{
    const auto& set = app::signalChains::builtIn();
    const auto expectedParamCount = dsp::paramSpecs (dsp::EffectType::mrCompero).size();
    REQUIRE (expectedParamCount == 23);

    // Vocals bus: existing Vocal glue stays active first; Mr Compero vocal hook is optional and bypassed.
    const auto* vocalsBus = set.bus ("vocals");
    REQUIRE (vocalsBus != nullptr);
    REQUIRE (vocalsBus->inserts.size() >= 2);
    CHECK (vocalsBus->inserts[0].effect == "compressor");
    CHECK_FALSE (vocalsBus->inserts[0].bypassed);
    const auto voxCompero = std::find_if (vocalsBus->inserts.begin(), vocalsBus->inserts.end(),
                                          [] (const auto& s) { return s.effect == "mrCompero"; });
    REQUIRE (voxCompero != vocalsBus->inserts.end());
    CHECK (voxCompero->bypassed);
    CHECK (voxCompero->label == "Dual-stage vocal chain (optional)");
    CHECK (voxCompero->params.size() == expectedParamCount);
    CHECK (voxCompero->params.at ("s1_fet") == 1.0f);
    CHECK (voxCompero->params.at ("s2_opto") == 1.0f);
    CHECK (voxCompero->params.at ("power") == 1.0f);

    // Drum bus chain: existing EQ and compressor stay active; Mr Compero drum glue hook is optional and bypassed.
    const auto* drumBus = set.chainFor ("drumBus");
    REQUIRE (drumBus != nullptr);
    REQUIRE (drumBus->inserts.size() >= 3);
    CHECK (drumBus->inserts[0].effect == "studioEq");
    CHECK_FALSE (drumBus->inserts[0].bypassed);
    CHECK (drumBus->inserts[1].effect == "compressor");
    CHECK_FALSE (drumBus->inserts[1].bypassed);
    const auto drumCompero = std::find_if (drumBus->inserts.begin(), drumBus->inserts.end(),
                                           [] (const auto& s) { return s.effect == "mrCompero"; });
    REQUIRE (drumCompero != drumBus->inserts.end());
    CHECK (drumCompero->bypassed);
    CHECK (drumCompero->label == "Dual-stage drum glue (optional)");
    CHECK (drumCompero->params.size() == expectedParamCount);
    CHECK (drumCompero->params.at ("s1_vca") == 1.0f);
    CHECK (drumCompero->params.at ("s2_vca") == 1.0f);
    CHECK (drumCompero->params.at ("s2_fet") == 1.0f);
    CHECK (std::abs (drumCompero->params.at ("mix") - 0.8f) < 1.0e-5f);

    // Round-trip through JSON produces zero problems and retains bypassed state.
    model::chains::ChainSet back;
    const auto problems = app::signalChains::parse (app::signalChains::toJson (set), back);
    INFO (problems.joinIntoString ("\n"));
    CHECK (problems.isEmpty());
    const auto* backVocals = back.bus ("vocals");
    REQUIRE (backVocals != nullptr);
    const auto backVocalsCompero = std::find_if (backVocals->inserts.begin(), backVocals->inserts.end(),
                                                 [] (const auto& s) { return s.effect == "mrCompero"; });
    REQUIRE (backVocalsCompero != backVocals->inserts.end());
    CHECK (backVocalsCompero->bypassed);
}

TEST_CASE ("Built-in signal chains expose optional bypassed Mr OSS hooks without altering active defaults", "[chains][oss]")
{
    const auto& set = app::signalChains::builtIn();
    const auto expectedParamCount = dsp::paramSpecs (dsp::EffectType::mrOss).size();
    REQUIRE (expectedParamCount == 14);

    // Lead vocal chain: all existing inserts stay active; Mr OSS vocal limiting amp hook is optional and bypassed.
    const auto* leadVocal = set.chainFor ("leadVocal");
    REQUIRE (leadVocal != nullptr);
    REQUIRE (leadVocal->inserts.size() >= 8);
    CHECK (leadVocal->inserts[0].effect == "studioEq");
    CHECK_FALSE (leadVocal->inserts[0].bypassed);
    CHECK (leadVocal->inserts[2].effect == "fetCompressor");
    CHECK_FALSE (leadVocal->inserts[2].bypassed);
    const auto voxOss = std::find_if (leadVocal->inserts.begin(), leadVocal->inserts.end(),
                                      [] (const auto& s) { return s.effect == "mrOss"; });
    REQUIRE (voxOss != leadVocal->inserts.end());
    CHECK (voxOss->bypassed);
    CHECK (voxOss->label == "Tube vocal limiting amp (optional)");
    CHECK (voxOss->params.size() == expectedParamCount);
    CHECK (voxOss->params.at ("input_db") == 26.0f);
    CHECK (voxOss->params.at ("ratio") == 1.0f);
    CHECK (voxOss->params.at ("sc_hf_db") == -3.0f);
    CHECK (voxOss->params.at ("interstage") == 1.0f);
    CHECK (voxOss->params.at ("oversample_4x") == 1.0f);
    CHECK (voxOss->params.at ("power") == 1.0f);

    // Bass chain: existing inserts stay active; Mr OSS bass hook is optional and bypassed.
    const auto* bass = set.chainFor ("bass");
    REQUIRE (bass != nullptr);
    REQUIRE (bass->inserts.size() >= 5);
    CHECK (bass->inserts[0].effect == "studioEq");
    CHECK_FALSE (bass->inserts[0].bypassed);
    const auto bassOss = std::find_if (bass->inserts.begin(), bass->inserts.end(),
                                       [] (const auto& s) { return s.effect == "mrOss"; });
    REQUIRE (bassOss != bass->inserts.end());
    CHECK (bassOss->bypassed);
    CHECK (bassOss->label == "Tube bass limiting amp (optional)");
    CHECK (bassOss->params.size() == expectedParamCount);
    CHECK (bassOss->params.at ("input_db") == 32.0f);
    CHECK (bassOss->params.at ("interstage") == 1.0f);
    CHECK (bassOss->params.at ("power") == 1.0f);

    // Vocals bus keeps its Mr Compero insert (untouched; the optional Mr Fab-pi hook now sits after it).
    const auto* vocalsBus = set.bus ("vocals");
    REQUIRE (vocalsBus != nullptr);
    CHECK (std::any_of (vocalsBus->inserts.begin(), vocalsBus->inserts.end(), [] (const auto& s) { return s.effect == "mrCompero"; }));

    // Round-trip through JSON produces zero problems and retains bypassed Mr OSS hooks.
    model::chains::ChainSet back;
    const auto problems = app::signalChains::parse (app::signalChains::toJson (set), back);
    INFO (problems.joinIntoString ("\n"));
    CHECK (problems.isEmpty());
    const auto* backLead = back.chainFor ("leadVocal");
    REQUIRE (backLead != nullptr);
    const auto backLeadOss = std::find_if (backLead->inserts.begin(), backLead->inserts.end(),
                                           [] (const auto& s) { return s.effect == "mrOss"; });
    REQUIRE (backLeadOss != backLead->inserts.end());
    CHECK (backLeadOss->bypassed);
    const auto* backBass = back.chainFor ("bass");
    REQUIRE (backBass != nullptr);
    CHECK (backBass->inserts.back().effect == "mrOss");
    CHECK (backBass->inserts.back().bypassed);
}

TEST_CASE ("Built-in signal chains expose optional bypassed Mr Boss hooks that parse cleanly from factory presets", "[chains][boss]")
{
    const auto& set = app::signalChains::builtIn();
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrBoss);
    REQUIRE (specs.size() == 6);

    std::vector<const model::chains::Step*> hooks;
    for (const auto& bus : set.buses)
        for (const auto& step : bus.inserts)
            if (step.effect == "mrBoss")
                hooks.push_back (&step);
    for (const auto& chain : set.chains)
        for (const auto& step : chain.inserts)
            if (step.effect == "mrBoss")
                hooks.push_back (&step);
    REQUIRE (hooks.size() >= 2);

    for (const auto* step : hooks)
    {
        INFO (step->label);
        CHECK (step->bypassed);   // optional: loaded switched off, so a chain sounds exactly as before
        CHECK_FALSE (step->label.empty());
        REQUIRE (step->params.size() == specs.size());
        for (const auto& spec : specs)
        {
            REQUIRE (step->params.count (spec.id) == 1);
            const float v = step->params.at (spec.id);
            CHECK (std::isfinite (v));
            CHECK (v >= spec.min);
            CHECK (v <= spec.max);
        }
        CHECK (step->params.at ("active") == 1.0f);
        CHECK (step->params.at ("oversample_4x") == 1.0f);
    }

    // The lead vocal chain carries a Silky hook and the drum bus a Crunchy one; every non-Boss insert keeps its own state.
    const auto* lead = set.chainFor ("leadVocal");
    REQUIRE (lead != nullptr);
    const auto voxBoss = std::find_if (lead->inserts.begin(), lead->inserts.end(), [] (const auto& s) { return s.effect == "mrBoss"; });
    REQUIRE (voxBoss != lead->inserts.end());
    CHECK (voxBoss->params.at ("type") == 3.0f);
    CHECK_FALSE (lead->inserts[0].bypassed);   // the first insert (Studio EQ) is still active

    const auto* drums = set.bus ("drums");
    REQUIRE (drums != nullptr);
    const auto drumBoss = std::find_if (drums->inserts.begin(), drums->inserts.end(), [] (const auto& s) { return s.effect == "mrBoss"; });
    REQUIRE (drumBoss != drums->inserts.end());
    CHECK (drumBoss->params.at ("type") == 1.0f);

    // A JSON round trip reports no problems and keeps the hooks bypassed.
    model::chains::ChainSet back;
    const auto problems = app::signalChains::parse (app::signalChains::toJson (set), back);
    INFO (problems.joinIntoString ("\n"));
    CHECK (problems.isEmpty());
    const auto* backLead = back.chainFor ("leadVocal");
    REQUIRE (backLead != nullptr);
    const auto backBoss = std::find_if (backLead->inserts.begin(), backLead->inserts.end(), [] (const auto& s) { return s.effect == "mrBoss"; });
    REQUIRE (backBoss != backLead->inserts.end());
    CHECK (backBoss->bypassed);
    CHECK (backBoss->params.size() == 6);

    // Invalid Mr Boss values in a user's chains file are refused with a reason; the rest still loads.
    model::chains::ChainSet user;
    const auto userProblems = app::signalChains::parse (R"({
        "buses": [ { "id": "vocals", "name": "Vox bus" } ],
        "chains": [ { "role": "leadVocal", "bus": "vocals", "inserts": [
            { "effect": "mrBoss", "params": { "drive": 0.5, "type": 4 }, "bypassed": true },
            { "effect": "mrBoss", "params": { "drive": 7.0 } },
            { "effect": "mrBoss", "preset": "mrBossNoSuchPreset" } ] } ] })", user);
    CHECK (userProblems.size() == 2);   // out-of-range DRIVE, unknown preset
    REQUIRE (user.chains.size() == 1);
    REQUIRE (user.chains[0].inserts.size() == 1);
    CHECK (user.chains[0].inserts[0].effect == "mrBoss");
    CHECK (user.chains[0].inserts[0].bypassed);
}


TEST_CASE ("Built-in signal chains expose optional bypassed Mr Fab-pi hooks that parse cleanly from factory presets", "[chains][fabpi]")
{
    const auto& set = app::signalChains::builtIn();
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrFabPi);
    REQUIRE (specs.size() == 454);
    const auto& bank = dsp::builtInPresets (dsp::EffectType::mrFabPi);
    REQUIRE (bank.size() == 24);

    std::vector<const model::chains::Step*> hooks;
    for (const auto& bus : set.buses)
        for (const auto& step : bus.inserts)
            if (step.effect == "mrFabPi")
                hooks.push_back (&step);
    for (const auto& chain : set.chains)
        for (const auto& step : chain.inserts)
            if (step.effect == "mrFabPi")
                hooks.push_back (&step);
    REQUIRE (hooks.size() >= 1);

    for (const auto* step : hooks)
    {
        INFO (step->label);
        CHECK (step->bypassed);   // optional: loaded switched off, so a chain sounds exactly as before
        CHECK_FALSE (step->label.empty());
        REQUIRE (step->params.size() == specs.size());   // a preset fills every setting
        for (const auto& spec : specs)
        {
            REQUIRE (step->params.count (spec.id) == 1);
            const float v = step->params.at (spec.id);
            CHECK (std::isfinite (v));
            CHECK (v >= spec.min);
            CHECK (v <= spec.max);
        }
        CHECK (step->params.at ("active") == 1.0f);
        // The values are exactly one of the 24 factory presets.
        bool matched = false;
        for (const auto& preset : bank)
        {
            const auto values = dsp::valuesFor (dsp::EffectType::mrFabPi, preset);
            bool same = true;
            for (size_t i = 0; i < specs.size() && same; ++i)
                same = std::abs (step->params.at (specs[i].id) - values[i]) < 1.0e-5f;
            matched = matched || same;
        }
        CHECK (matched);
    }

    // Every existing insert keeps its own state: the hooks never switch anything else off.
    const auto* vocals = set.bus ("vocals");
    REQUIRE (vocals != nullptr);
    CHECK (std::any_of (vocals->inserts.begin(), vocals->inserts.end(), [] (const auto& s) { return s.effect == "mrFabPi"; }));
    CHECK_FALSE (vocals->inserts[0].bypassed);
    const auto* drums = set.bus ("drums");
    REQUIRE (drums != nullptr);
    CHECK (std::any_of (drums->inserts.begin(), drums->inserts.end(), [] (const auto& s) { return s.effect == "mrFabPi"; }));

    // A JSON round trip reports no problems and keeps the hooks bypassed.
    model::chains::ChainSet back;
    const auto problems = app::signalChains::parse (app::signalChains::toJson (set), back);
    INFO (problems.joinIntoString ("\n"));
    CHECK (problems.isEmpty());
    size_t backHooks = 0;
    for (const auto& bus : back.buses)
        for (const auto& step : bus.inserts)
            if (step.effect == "mrFabPi")
            {
                ++backHooks;
                CHECK (step.bypassed);
                CHECK (step.params.size() == specs.size());
            }
    for (const auto& chain : back.chains)
        for (const auto& step : chain.inserts)
            if (step.effect == "mrFabPi")
            {
                ++backHooks;
                CHECK (step.bypassed);
                CHECK (step.params.size() == specs.size());
            }
    CHECK (backHooks == hooks.size());

    // Invalid Mr Fab-pi values in a user's chains file are refused with a reason; the rest still loads.
    model::chains::ChainSet user;
    const auto userProblems = app::signalChains::parse (R"({
        "buses": [ { "id": "vocals", "name": "Vox bus" } ],
        "chains": [ { "role": "leadVocal", "bus": "vocals", "inserts": [
            { "effect": "mrFabPi", "params": { "b01_enabled": 1, "b01_gain": 3.0, "processingMode": 0 }, "bypassed": true },
            { "effect": "mrFabPi", "params": { "b01_gain": 99.0 } },
            { "effect": "mrFabPi", "preset": "mrFabPiNoSuchPreset" } ] } ] })", user);
    CHECK (userProblems.size() == 2);   // out-of-range gain, unknown preset
    REQUIRE (user.chains.size() == 1);
    REQUIRE (user.chains[0].inserts.size() == 1);
    CHECK (user.chains[0].inserts[0].effect == "mrFabPi");
    CHECK (user.chains[0].inserts[0].bypassed);
    CHECK (user.chains[0].inserts[0].params.at ("b01_gain") == 3.0f);
}

TEST_CASE ("Built-in signal chains expose optional bypassed Mr Soother hooks that parse cleanly from factory presets", "[chains][soother]")
{
    const auto& set = app::signalChains::builtIn();
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSoother);
    REQUIRE (specs.size() == 80);
    const auto& bank = dsp::builtInPresets (dsp::EffectType::mrSoother);
    REQUIRE (bank.size() == 44);

    std::vector<const model::chains::Step*> hooks;
    for (const auto& bus : set.buses)
        for (const auto& step : bus.inserts)
            if (step.effect == "mrSoother")
                hooks.push_back (&step);
    for (const auto& chain : set.chains)
        for (const auto& step : chain.inserts)
            if (step.effect == "mrSoother")
                hooks.push_back (&step);
    REQUIRE (hooks.size() >= 2);   // the Vocal hook (R01) and the Master hook (M01)

    bool sawVocalHook = false, sawMasterHook = false;
    for (const auto* step : hooks)
    {
        INFO (step->label);
        CHECK (step->bypassed);   // optional: loaded switched off, so a chain sounds exactly as before
        CHECK_FALSE (step->label.empty());
        REQUIRE (step->params.size() == specs.size());   // a preset fills every setting
        for (const auto& spec : specs)
        {
            REQUIRE (step->params.count (spec.id) == 1);
            const float v = step->params.at (spec.id);
            CHECK (std::isfinite (v));
            CHECK (v >= spec.min);
            CHECK (v <= spec.max);
        }
        // The values are exactly one of the 44 factory presets.
        const dsp::BuiltInPreset* matchedPreset = nullptr;
        for (const auto& preset : bank)
        {
            const auto values = dsp::valuesFor (dsp::EffectType::mrSoother, preset);
            bool same = true;
            for (size_t i = 0; i < specs.size() && same; ++i)
                same = std::abs (step->params.at (specs[i].id) - values[i]) < 1.0e-5f;
            if (same)
            {
                matchedPreset = &preset;
                break;
            }
        }
        REQUIRE (matchedPreset != nullptr);
        sawVocalHook = sawVocalHook || matchedPreset->id == "mrSootherR01";
        sawMasterHook = sawMasterHook || matchedPreset->id == "mrSootherM01";
        // A hook never asks for an external key or tracking by itself except where its preset does.
        CHECK (step->params.at ("lowLatency") == 0.0f);
    }
    CHECK (sawVocalHook);
    CHECK (sawMasterHook);

    // Every existing insert keeps its own state: the hooks never switch anything else off.
    const auto* vocals = set.bus ("vocals");
    REQUIRE (vocals != nullptr);
    CHECK_FALSE (vocals->inserts[0].bypassed);

    // A JSON round trip reports no problems and keeps the hooks bypassed.
    model::chains::ChainSet back;
    const auto problems = app::signalChains::parse (app::signalChains::toJson (set), back);
    INFO (problems.joinIntoString ("\n"));
    CHECK (problems.isEmpty());
    size_t backHooks = 0;
    for (const auto& bus : back.buses)
        for (const auto& step : bus.inserts)
            if (step.effect == "mrSoother")
            {
                ++backHooks;
                CHECK (step.bypassed);
                CHECK (step.params.size() == specs.size());
            }
    for (const auto& chain : back.chains)
        for (const auto& step : chain.inserts)
            if (step.effect == "mrSoother")
            {
                ++backHooks;
                CHECK (step.bypassed);
                CHECK (step.params.size() == specs.size());
            }
    CHECK (backHooks == hooks.size());

    // Invalid Mr Soother values in a user's chains file are refused with a reason; the rest still loads.
    model::chains::ChainSet user;
    const auto userProblems = app::signalChains::parse (R"({
        "buses": [ { "id": "vocals", "name": "Vox bus" } ],
        "chains": [ { "role": "leadVocal", "bus": "vocals", "inserts": [
            { "effect": "mrSoother", "params": { "b01_enabled": 1, "b01_sens": 3.0, "depth": 30 }, "bypassed": true },
            { "effect": "mrSoother", "params": { "b01_sens": 99.0 } },
            { "effect": "mrSoother", "preset": "mrSootherNoSuchPreset" } ] } ] })", user);
    CHECK (userProblems.size() == 2);   // out-of-range sensitivity, unknown preset
    REQUIRE (user.chains.size() == 1);
    REQUIRE (user.chains[0].inserts.size() == 1);
    CHECK (user.chains[0].inserts[0].effect == "mrSoother");
    CHECK (user.chains[0].inserts[0].bypassed);
    CHECK (user.chains[0].inserts[0].params.at ("b01_sens") == 3.0f);
}

TEST_CASE ("Built-in signal chains exclude retired Mr. Vocal Studio while legacy user chains preserve all three aliases losslessly", "[chains][retired]")
{
    const auto& set = app::signalChains::builtIn();

    // Built-in chains must have zero retired native Mr. Vocal Studio entries and zero 10-insert overflow.
    for (const auto& bus : set.buses)
    {
        INFO ("bus " << bus.id << " inserts=" << bus.inserts.size());
        CHECK (bus.inserts.size() <= static_cast<size_t> (model::MixerChannel::maxEffects));
        for (const auto& step : bus.inserts)
            CHECK_FALSE (dsp::isRetiredNativeEffectId (step.effect));
    }
    for (const auto& chain : set.chains)
    {
        INFO ("chain " << chain.role << " inserts=" << chain.inserts.size());
        CHECK (chain.inserts.size() <= static_cast<size_t> (model::MixerChannel::maxEffects));
        for (const auto& step : chain.inserts)
            CHECK_FALSE (dsp::isRetiredNativeEffectId (step.effect));
    }

    // Built-in chain JSON round-trips cleanly with zero problems.
    model::chains::ChainSet cleanBack;
    const auto cleanProblems = app::signalChains::parse (app::signalChains::toJson (set), cleanBack);
    INFO (cleanProblems.joinIntoString ("\n"));
    CHECK (cleanProblems.isEmpty());

    // Legacy user signal chain with ALL THREE retired aliases, params, opaque pluginState, bypass flags,
    // unknown custom fields, and neighboring active effects preserves slot order and data losslessly.
    const juce::String legacyJson = R"({
      "version": 1,
      "buses": [
        {
          "id": "vocals",
          "name": "Vocals bus",
          "inserts": [
            { "effect": "eq", "label": "Pre EQ", "params": { "lowCut": 80 } },
            { "effect": "mrVocalStudio", "preset": "mrVocalStudioV01", "label": "Legacy Rack 1", "bypassed": false,
              "pluginState": "MVS_OPAQUE_STATE_V1:child0=mrSoother", "customTag": "keep-me",
              "params": { "macroWarmth": 28.5, "macroMix": 100.0 } },
            { "effect": "mr_vocal_studio", "label": "Legacy Rack 2", "bypassed": true,
              "pluginState": "MVS_OPAQUE_STATE_V2", "params": { "inputTrimDb": -1.5 } },
            { "effect": "native:mr_vocal_studio", "label": "Legacy Rack 3", "bypassed": false,
              "params": { "outputTrimDb": 2.0 } },
            { "effect": "mrSoother", "label": "Post Soother", "params": { "b01_sens": 2.5 } }
          ]
        }
      ],
      "chains": [
        {
          "role": "leadVocal",
          "bus": "vocals",
          "inserts": [
            { "effect": "mrAutoPitch", "label": "PitchTune", "params": {} },
            { "effect": "mrVocalStudio", "plugin": "Mr. Vocal Studio", "label": "Old Lead Rack", "bypassed": false,
              "params": { "macroPresence": 35.0 } },
            { "effect": "mrVocalRider", "label": "Vocal Rider", "params": {} }
          ]
        }
      ]
    })";

    model::chains::ChainSet legacy;
    const auto legacyNotices = app::signalChains::parse (legacyJson, legacy);
    REQUIRE (legacyNotices.size() == 4);
    for (const auto& n : legacyNotices)
        CHECK (n.contains ("Mr. Vocal Studio (legacy built-in, unavailable)"));

    const auto* vBus = legacy.bus ("vocals");
    REQUIRE (vBus != nullptr);
    REQUIRE (vBus->inserts.size() == 5);
    CHECK (vBus->inserts[0].effect == "eq");
    CHECK (vBus->inserts[1].effect == "mrVocalStudio");
    CHECK (vBus->inserts[1].preset == "mrVocalStudioV01");
    CHECK_FALSE (vBus->inserts[1].bypassed);
    CHECK (vBus->inserts[1].pluginState == "MVS_OPAQUE_STATE_V1:child0=mrSoother");
    CHECK (vBus->inserts[1].params.at ("macroWarmth") == 28.5f);
    CHECK (vBus->inserts[1].unknownFieldsJson.count ("customTag") == 1);
    CHECK (vBus->inserts[2].effect == "mr_vocal_studio");
    CHECK (vBus->inserts[2].bypassed);
    CHECK (vBus->inserts[2].pluginState == "MVS_OPAQUE_STATE_V2");
    CHECK (vBus->inserts[3].effect == "native:mr_vocal_studio");
    CHECK (vBus->inserts[3].params.at ("outputTrimDb") == 2.0f);
    CHECK (vBus->inserts[4].effect == "mrSoother");

    // Round-trip save-as -> reload keeps every retired alias, param, opaque blob, bypass flag, unknown field, and slot order.
    const auto roundTrippedJson = app::signalChains::toJson (legacy);
    model::chains::ChainSet reloaded;
    const auto reloadNotices = app::signalChains::parse (roundTrippedJson, reloaded);
    CHECK (reloadNotices.size() == 4);
    const auto* rBus = reloaded.bus ("vocals");
    REQUIRE (rBus != nullptr);
    REQUIRE (rBus->inserts.size() == 5);
    CHECK (rBus->inserts[1].effect == "mrVocalStudio");
    CHECK (rBus->inserts[1].preset == "mrVocalStudioV01");
    CHECK (rBus->inserts[1].pluginState == "MVS_OPAQUE_STATE_V1:child0=mrSoother");
    CHECK (rBus->inserts[1].params.at ("macroWarmth") == 28.5f);
    CHECK (rBus->inserts[1].unknownFieldsJson.count ("customTag") == 1);
    CHECK (rBus->inserts[2].effect == "mr_vocal_studio");
    CHECK (rBus->inserts[2].bypassed);
    CHECK (rBus->inserts[3].effect == "native:mr_vocal_studio");
    CHECK (rBus->inserts[4].effect == "mrSoother");

    // Applying a legacy chain must NEVER instantiate a native mrVocalStudio or auto-substitute an external VST3!
    model::Project proj;
    proj.mixer.resize (3);
    proj.mixer[1].name = "Lead Vocal";
    proj.mixer[1].role = "leadVocal";
    const auto tr = proj.addTrack ("Lead Vocal", model::TrackKind::audio);
    proj.findTrack (tr)->mixerChannel = 1;
    bool finderCalledForMvs = false;
    const auto report = model::chains::apply (proj, reloaded, { 1 }, { true, false }, [&] (const std::string& name) -> std::string
    {
        if (name == "Mr. Vocal Studio")
        {
            finderCalledForMvs = true;
            return "/mock/plugins/Mr. Vocal Studio.vst3";
        }
        return {};
    });
    CHECK_FALSE (finderCalledForMvs);
    REQUIRE (proj.mixer[1].effects.size() == 2);
    CHECK (proj.mixer[1].effects[0].type == "mrAutoPitch");
    CHECK (proj.mixer[1].effects[1].type == "mrVocalRider");
    CHECK_FALSE (report.notices.empty());
}
namespace
{
    const char* const version2 = R"({
        "version": 2, "revision": 5, "future": { "a": [ 1, 2 ] },
        "buses": [ { "id": "mix", "name": "Mix" },
                   { "id": "drums", "name": "Drums", "parent": "mix", "colour": "red", "inserts": [ { "effect": "studioEq", "params": { "lowCut": 30 } } ] } ],
        "returns": [ { "id": "crush", "name": "Drum crush", "parent": "mix", "feedsInto": "snarePlate", "feedsIntoDb": -20,
                       "inserts": [ { "effect": "compressor", "params": { "ratio": 10 } }, { "effect": "saturator" } ],
                       "variants": [ { "id": "glue", "name": "Glue crush", "changes": [ { "slot": 1, "effect": { "effect": "mrGlue" } } ] } ] } ],
        "chains": [ { "id": "chain.kick", "name": "Kick punch", "role": "kick", "bus": "drums", "source": "Roles row 6",
            "inserts": [ { "effect": "studioEq", "params": { "lowCut": 30 }, "source": "Inserts row 20" },
                         { "effect": "compressor", "label": "Duck", "key": "bass" } ],
            "sends": [ { "return": "crush", "throw": true, "levelDb": -18, "why": "blend" } ],
            "variants": [ { "id": "tight", "name": "Tight", "notes": "Listen", "changes": [
                                { "slot": 1, "params": { "lowCut": 45 } }, { "slot": 2, "on": false }, { "insertAt": 3, "effect": { "effect": "softClipper" } },
                                { "move": 3, "to": 1 }, { "silenceSends": true }, { "return": "crush", "levelDb": -12 }, { "pan": 0.5 }, { "mono": true } ],
                            "choices": [ { "id": "dry", "name": "Dry", "changes": [ { "return": "crush", "silent": true } ] } ] },
                          { "id": "new", "name": "New", "changes": [ { "chain": [ { "effect": "gate" } ] }, { "slot": 1, "effect": { "effect": "deEsser" } } ] } ] } ] })";
}

TEST_CASE ("A version 2 chain file reads and saves without losing anything", "[chains][v2]")
{
    model::chains::ChainSet set;
    const auto problems = app::signalChains::parse (version2, set);
    INFO (problems.joinIntoString ("\n"));
    REQUIRE (problems.isEmpty());
    CHECK (set.revision == 5);
    CHECK (set.bus ("drums")->parent == "mix");
    REQUIRE (set.returnSpec ("crush") != nullptr);
    CHECK (set.returnSpec ("crush")->inserts.size() == 2);
    CHECK (set.returnSpec ("crush")->feedsInto == "snarePlate");
    const auto glue = model::chains::withVariant (*set.returnSpec ("crush"), "glue");
    REQUIRE (glue.has_value());
    CHECK (glue->inserts.front().effect == "mrGlue");
    CHECK (glue->inserts.size() == 2);
    const auto* kick = set.chainFor ("kick");
    REQUIRE (kick != nullptr);
    CHECK (kick->id == "chain.kick");
    CHECK (kick->inserts[1].keyRole == "bass");
    REQUIRE (kick->variants.size() == 2);
    const auto tight = model::chains::withVariant (*kick, "tight", "dry");
    REQUIRE (tight.has_value());
    CHECK (tight->inserts.front().effect == "softClipper");
    CHECK (tight->sends.front().isThrow);
    CHECK (model::chains::withVariant (*kick, "new")->inserts.front().effect == "deEsser");

    const auto saved = app::signalChains::toJson (set);
    model::chains::ChainSet back;
    CHECK (app::signalChains::parse (saved, back).isEmpty());
    CHECK (app::signalChains::toJson (back) == saved);
    const auto root = juce::JSON::parse (saved);
    CHECK (static_cast<int> (root["version"]) == 2);
    CHECK (root["future"]["a"].size() == 2);                       // fields this version does not know
    CHECK (root["buses"][1]["colour"].toString() == "red");
    CHECK (root["chains"][0]["source"].toString() == "Roles row 6");
    CHECK (root["chains"][0]["inserts"][0]["source"].toString() == "Inserts row 20");
    CHECK (root["chains"][0]["sends"][0]["why"].toString() == "blend");
    CHECK (root["chains"][0]["variants"][0]["changes"].size() == 8);
}

TEST_CASE ("The factory file saves as version 1 and gives the same chains through the new reader", "[chains][v2]")
{
    const auto saved = app::signalChains::toJson (app::signalChains::builtIn());
    CHECK (static_cast<int> (juce::JSON::parse (saved)["version"]) == 1);
    model::chains::ChainSet back;
    CHECK (app::signalChains::parse (saved, back).isEmpty());
    CHECK (app::signalChains::toJson (back) == saved);
    const auto layered = app::signalChains::layer (app::signalChains::builtIn(), back);
    CHECK (layered.personalRoles.empty());
    CHECK (app::signalChains::toJson (layered.set) == saved);
}

TEST_CASE ("Wrong references in a chain file say where they are", "[chains][v2]")
{
    model::chains::ChainSet set;
    const auto problems = app::signalChains::parse (R"({ "version": 2,
        "buses": [ { "id": "a", "name": "A", "parent": "b" }, { "id": "b", "name": "B", "parent": "a" }, { "id": "c", "name": "C", "parent": "zz" } ],
        "returns": [ { "id": "r", "name": "R", "parent": "zz", "feedsInto": "none" },
                     { "id": "p", "name": "P", "feedsInto": "q" }, { "id": "q", "name": "Q", "feedsInto": "p", "inserts": [ { "effect": "mrGlue" } ],
                       "variants": [ { "id": "pan", "changes": [ { "pan": 1 } ] } ] } ],
        "chains": [ { "role": "kick", "inserts": [ { "effect": "studioEq" }, { "effect": "studioEq", "params": { "nope": 1 }, "source": "Inserts row 21" },
                                                   { "effect": "compressor", "key": "kazoo" } ],
                      "variants": [ { "id": "v", "source": "Variants row 9", "changes": [ { "slot": 1, "on": false }, { "slot": 7, "on": true } ] },
                                    { "id": "w", "changes": [ { "return": "none", "levelDb": -10 } ] },
                                    { "id": "x", "changes": [ { "slot": 1, "params": { "lowCut": 1e9 } } ] },
                                    { "id": "y", "changes": [ { "mono": true } ] }, { "id": "y", "changes": [] } ] },
                    { "role": "snare", "id": "same" }, { "role": "clap", "id": "same", "source": "Roles row 8" } ] })", set);
    const auto all = problems.joinIntoString ("\n");
    INFO (all);
    for (const auto* part : { "parents go round in a circle", "P: its returns feed each other in a circle", "can only change its effects",
                              "the id \"same\" was left out, Roles row 8", "C: no bus \"zz\"", "R: no bus \"zz\"", "R: no return \"none\"", "slot 2, Inserts row 21", "unknown role \"kazoo\"",
                              "variant \"v\", Variants row 9, change 2: there is no slot 7", "no return \"none\"", "variant \"x\", change 1", "id of its own" })
    {
        INFO (part);
        CHECK (all.contains (part));
    }
    REQUIRE (set.chainFor ("kick") != nullptr);
    REQUIRE (set.chainFor ("kick")->variants.size() == 1);   // half a variant is never kept
    CHECK (set.chainFor ("kick")->variants.front().id == "y");
}

TEST_CASE ("A chain file from a newer version is refused and never written over", "[chains][v2]")
{
    const auto folder = juce::File::createTempFile ("chains-newer");
    REQUIRE (folder.createDirectory());
    const auto file = app::signalChains::userFile (folder);
    const juce::String newer = R"({ "version": 3, "chains": [ { "role": "kick", "inserts": [ { "effect": "gate" } ] } ] })";
    REQUIRE (file.replaceWithText (newer));
    juce::StringArray problems;
    CHECK (app::signalChains::load (folder, problems).chains.size() == app::signalChains::builtIn().chains.size());
    CHECK (problems.joinIntoString ("\n").contains ("newer"));
    CHECK (app::signalChains::loadLayered (folder, problems).personalRoles.empty());
    CHECK (app::signalChains::saveUserFile (folder, app::signalChains::builtIn()).failed());
    CHECK (file.loadFileAsString() == newer);
    folder.deleteRecursively();
}

TEST_CASE ("Only chains the user edited go over the factory set", "[chains][v2]")
{
    const auto folder = juce::File::createTempFile ("chains-layered");
    auto personal = app::signalChains::builtIn();
    for (auto& c : personal.chains)
        if (c.role == "kick")
            c.inserts.resize (1);
    REQUIRE (app::signalChains::saveUserFile (folder, personal).wasOk());
    const auto file = app::signalChains::userFile (folder);
    const auto before = file.loadFileAsString();

    juce::StringArray problems;
    const auto now = app::signalChains::loadLayered (folder, problems);
    CHECK (problems.isEmpty());
    CHECK (now.personalRoles == std::vector<std::string> { "kick" });
    CHECK (now.set.chainFor ("kick")->inserts.size() == 1);
    CHECK (file.loadFileAsString() == before);   // only read

    // A newer factory set: a new role, a changed snare, and none of the old buses.
    model::chains::ChainSet newer;
    newer.buses.push_back ({ "kit", "Kit", {}, "", {} });
    model::chains::Chain violins, snare;
    violins.role = "violins";
    snare.role = "snare";
    snare.bus = "kit";
    newer.chains = { violins, snare };
    model::chains::ChainSet mine;
    (void) app::signalChains::parse (before, mine);
    const auto over = app::signalChains::layer (newer, mine);
    CHECK (over.set.chainFor ("violins") != nullptr);                  // from the factory
    CHECK (over.set.chainFor ("snare")->bus == "kit");                 // an unedited old copy gives way
    REQUIRE (over.set.chainFor ("kick") != nullptr);                   // the user's own stays
    CHECK (over.set.bus (over.set.chainFor ("kick")->bus) != nullptr); // with the bus it needs
    CHECK (over.set.chainFor ("piano") == nullptr);

    // An edited group from a file that cannot name a parent still feeds what the factory says.
    model::chains::ChainSet tree;
    tree.buses.push_back ({ "mix", "Mix", {}, "", {} });
    tree.buses.push_back ({ "drums", "Drums", {}, "mix", {} });
    model::chains::ChainSet edited;
    edited.buses.push_back ({ "drums", "My drums", {}, "", {} });
    const auto kept = app::signalChains::layer (tree, edited);
    CHECK (kept.set.bus ("drums")->name == "My drums");
    CHECK (kept.set.bus ("drums")->parent == "mix");
    folder.deleteRecursively();
}

TEST_CASE ("An unedited copy of an older factory chain is not taken for the user's", "[chains][v2]")
{
    model::chains::ChainSet old;   // the first shipped version of this chain, which no current file has
    (void) app::signalChains::parse (R"json({ "buses": [ { "id": "vocals", "name": "Bus" } ], "chains": [ {"role": "leadVocal", "bus": "vocals", "mono": true, "inserts": [{"effect": "studioEq", "label": "Clean-up EQ", "params": {"lowCut": 90, "f3": 300, "g3": -2.5, "q3": 1.6, "f5": 2500, "g5": -1.5, "q5": 2.0}}, {"effect": "deEsser", "label": "De-esser (first pass)", "params": {"freq": 6500, "threshold": -30, "range": -3, "wide": 0}}, {"effect": "compressor", "label": "Fast peak catcher", "params": {"threshold": -20, "ratio": 4, "attack": 2, "release": 60, "knee": 3, "makeup": 2, "mix": 1.0}}, {"effect": "compressor", "label": "Smooth leveller", "params": {"threshold": -24, "ratio": 2, "attack": 30, "release": 250, "knee": 10, "makeup": 2, "mix": 1.0}}, {"effect": "studioEq", "label": "Tone EQ", "params": {"f5": 4000, "g5": 1.5, "q5": 0.9, "f1": 180, "g1": 1.0, "f7": 11000, "g7": 2.0}}, {"effect": "saturator", "label": "Warmth", "params": {"drive": 4, "tone": 12000, "output": -2.5, "mix": 0.5}}, {"effect": "deEsser", "label": "De-esser (polish)", "params": {"freq": 7500, "threshold": -32, "range": -2, "wide": 0}}], "sends": [{"bus": "Reverb bus", "levelDb": -18}, {"bus": "Delay bus", "levelDb": -22}], "trimTargetDb": -18.0} ] })json", old);
    REQUIRE (old.chains.size() == 1);
    CHECK (app::signalChains::wasShipped (old.chains.front()));
    old.chains.front().trimTargetDb -= 3.0f;
    CHECK_FALSE (app::signalChains::wasShipped (old.chains.front()));
}
