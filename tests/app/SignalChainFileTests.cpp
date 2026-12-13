#include "SignalChainFile.h"

#include <ms/model/Roles.h>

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
    for (const auto* role : { "leadVocal", "kick", "snare", "toms", "hiHat", "openHat", "cymbals", "ride", "percussion",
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
        CHECK (a.sends.size() == b.sends.size());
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
