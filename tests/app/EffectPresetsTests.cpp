#include "EffectPresets.h"

#include <ms/dsp/BuiltInPresets.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms;
using Catch::Approx;

TEST_CASE ("Effect presets round-trip through JSON and keep only known parameters", "[effectPresets]")
{
    app::effectPresets::UserPreset p;
    p.type = dsp::EffectType::studioEq;
    p.name = "My vocal";
    p.description = "Warm and close";
    p.params = { { "lowCut", 90.0f }, { "g7", 1.5f }, { "notAParam", 3.0f } };
    const auto json = app::effectPresets::toJson (p);
    CHECK_FALSE (json.contains ("notAParam"));

    const auto back = app::effectPresets::fromJson (json);
    REQUIRE (back.has_value());
    CHECK (back->type == dsp::EffectType::studioEq);
    CHECK (back->name == "My vocal");
    CHECK (back->description == "Warm and close");
    CHECK (back->params.size() == 2);
    CHECK (back->params.at ("lowCut") == Approx (90.0f));

    const auto values = app::effectPresets::valuesFor (*back);
    const auto& specs = dsp::paramSpecs (dsp::EffectType::studioEq);
    REQUIRE (values.size() == specs.size());
    CHECK (values[static_cast<size_t> (dsp::paramIndex (dsp::EffectType::studioEq, "lowCut"))] == Approx (90.0f));
    CHECK (values[static_cast<size_t> (dsp::paramIndex (dsp::EffectType::studioEq, "g1"))] == Approx (0.0f));
}

TEST_CASE ("Effect presets refuse broken files and clamp values", "[effectPresets]")
{
    CHECK_FALSE (app::effectPresets::fromJson ("not json").has_value());
    CHECK_FALSE (app::effectPresets::fromJson (R"({"format":"msstage","name":"x"})").has_value());
    CHECK_FALSE (app::effectPresets::fromJson (R"({"format":"mseffect","effect":"nope","name":"x"})").has_value());
    CHECK_FALSE (app::effectPresets::fromJson (R"({"format":"mseffect","effect":"studioEq","name":"  "})").has_value());
    const auto p = app::effectPresets::fromJson (R"({"format":"mseffect","effect":"studioEq","name":"Loud","params":{"g1":99}})");
    REQUIRE (p.has_value());
    CHECK (p->params.at ("g1") == Approx (18.0f));
}

TEST_CASE ("Effect presets save, list by name and replace a preset of the same name", "[effectPresets]")
{
    const auto root = juce::File::createTempFile ("ms-effect-presets");
    const auto folder = app::effectPresets::folderFor (root, dsp::EffectType::studioEq);
    CHECK (folder.getFileName() == "Mr Studio EQ");
    const auto legacy = app::effectPresets::legacyFolderFor (root, dsp::EffectType::studioEq);
    CHECK (legacy.getFileName() == "Studio EQ");
    CHECK (app::effectPresets::folderFor (root, dsp::EffectType::compressor).getFileName() == "Mr Compressor");
    CHECK (app::effectPresets::legacyFolderFor (root, dsp::EffectType::compressor).getFileName() == "Compressor");
    CHECK (app::effectPresets::folderFor (root, dsp::EffectType::spaceReverb).getFileName() == "Mr Space reverb");
    CHECK (app::effectPresets::legacyFolderFor (root, dsp::EffectType::spaceReverb).getFileName() == "Space reverb");
    app::effectPresets::UserPreset a;
    a.name = "Bright";
    a.params = { { "g7", 2.0f } };
    REQUIRE (app::effectPresets::save (folder, a).wasOk());
    a.params = { { "g7", 3.0f } };
    REQUIRE (app::effectPresets::save (folder, a).wasOk());
    app::effectPresets::UserPreset b;
    b.name = "Air 2";
    REQUIRE (app::effectPresets::save (folder, b).wasOk());
    folder.getChildFile ("broken.mseffect").replaceWithText ("{");

    // Verify legacy pre-rename folder presets are preserved seamlessly via listFor()
    app::effectPresets::UserPreset legacyOnly;
    legacyOnly.name = "Legacy Vocal";
    legacyOnly.params = { { "lowCut", 100.0f } };
    REQUIRE (app::effectPresets::save (legacy, legacyOnly).wasOk());

    const auto list = app::effectPresets::list (folder);
    REQUIRE (list.size() == 2);
    CHECK (list[0].name == "Air 2");
    CHECK (list[1].name == "Bright");
    CHECK (list[1].params.at ("g7") == Approx (3.0f));
    CHECK (list[1].file.existsAsFile());

    const auto merged = app::effectPresets::listFor (root, dsp::EffectType::studioEq);
    REQUIRE (merged.size() == 3);
    CHECK (merged[2].name == "Legacy Vocal");
    CHECK (app::effectPresets::save (folder, {}).failed());
    root.deleteRecursively();
}

TEST_CASE ("User presets stay separate from factory banks across all 14 newly populated effects", "[effectPresets]")
{
    const auto root = juce::File::createTempFile ("ms-14banks-user-presets");
    constexpr dsp::EffectType newlyPopulated[] {
        dsp::EffectType::limiter, dsp::EffectType::compressor, dsp::EffectType::eq,
        dsp::EffectType::deEsser, dsp::EffectType::reverb, dsp::EffectType::delay,
        dsp::EffectType::gate, dsp::EffectType::saturator, dsp::EffectType::softClipper,
        dsp::EffectType::transientShaper, dsp::EffectType::chorus, dsp::EffectType::pitchShift,
        dsp::EffectType::phaser, dsp::EffectType::filter
    };

    for (auto type : newlyPopulated)
    {
        REQUIRE (! dsp::builtInPresets (type).empty());
        const auto folder = app::effectPresets::folderFor (root, type);
        app::effectPresets::UserPreset custom;
        custom.type = type;
        custom.name = "My Custom Setting";
        custom.description = "User preset saved under Yours";
        const auto& specs = dsp::paramSpecs (type);
        REQUIRE (! specs.empty());
        custom.params[specs.front().id] = specs.front().defaultValue;
        REQUIRE (app::effectPresets::save (folder, custom).wasOk());

        const auto listed = app::effectPresets::listFor (root, type);
        REQUIRE (listed.size() == 1);
        CHECK (listed.front().name == "My Custom Setting");
        CHECK (listed.front().type == type);
    }

    root.deleteRecursively();
}

TEST_CASE ("Mr Limiter user presets coexist with 40 factory presets and preserve legacy Limiter folder", "[effectPresets][limiter]")
{
    REQUIRE (dsp::builtInPresets (dsp::EffectType::limiter).size() == 40);

    const auto root = juce::File::createTempFile ("ms-limiter-presets");
    const auto folder = app::effectPresets::folderFor (root, dsp::EffectType::limiter);
    const auto legacy = app::effectPresets::legacyFolderFor (root, dsp::EffectType::limiter);
    CHECK (folder.getFileName() == "Mr Limiter");
    CHECK (legacy.getFileName() == "Limiter");

    app::effectPresets::UserPreset custom;
    custom.type = dsp::EffectType::limiter;
    custom.name = "My Custom Master";
    custom.description = "User saved limiter setting";
    custom.params = { { "ceiling", -0.8f }, { "gain", 2.2f }, { "release", 95.0f } };
    REQUIRE (app::effectPresets::save (folder, custom).wasOk());

    app::effectPresets::UserPreset oldUser;
    oldUser.type = dsp::EffectType::limiter;
    oldUser.name = "Old Limiter Favorite";
    oldUser.params = { { "ceiling", -1.5f }, { "gain", 1.0f }, { "release", 120.0f } };
    REQUIRE (app::effectPresets::save (legacy, oldUser).wasOk());

    const auto merged = app::effectPresets::listFor (root, dsp::EffectType::limiter);
    REQUIRE (merged.size() == 2);
    CHECK (merged[0].name == "My Custom Master");
    CHECK (merged[0].params.at ("ceiling") == Approx (-0.8f));
    CHECK (merged[0].params.at ("gain") == Approx (2.2f));
    CHECK (merged[0].params.at ("release") == Approx (95.0f));
    CHECK (merged[1].name == "Old Limiter Favorite");
    CHECK (merged[1].params.at ("ceiling") == Approx (-1.5f));

    // Factory registry stays strictly read-only and intact.
    CHECK (dsp::builtInPresets (dsp::EffectType::limiter).size() == 40);
    root.deleteRecursively();
}

TEST_CASE ("User presets are guarded: size cap, numeric values only, reserved names and atomic save", "[effectPresets][presets][britie]")
{
    const auto root = juce::File::createTempFile ("ms-britie-presets");
    const auto folder = app::effectPresets::folderFor (root, dsp::EffectType::mrBritie);
    CHECK (folder.getFileName() == juce::String (dsp::displayName (dsp::EffectType::mrBritie)));
    REQUIRE (folder.createDirectory());

    SECTION ("Reserved, dot-only and traversing names never produce a file outside the folder")
    {
        for (const char* bad : { "", "   ", ".", "..", "...", "///", "\\\\", "CON", "con", "NUL", "aux", "PRN", "COM1", "lpt9", "CON.txt" })
        {
            INFO ("name '" << bad << "'");
            app::effectPresets::UserPreset p;
            p.type = dsp::EffectType::mrBritie;
            p.name = bad;
            CHECK (app::effectPresets::fileFor (folder, p.name) == juce::File());
            CHECK (app::effectPresets::save (folder, p).failed());
        }

        app::effectPresets::UserPreset evil;
        evil.type = dsp::EffectType::mrBritie;
        evil.name = "../../evil";
        const auto target = app::effectPresets::fileFor (folder, evil.name);
        if (target != juce::File())
            CHECK (target.isAChildOf (folder));
        (void) app::effectPresets::save (folder, evil);
        CHECK_FALSE (root.getChildFile ("evil.mseffect").exists());
        CHECK_FALSE (root.getParentDirectory().getChildFile ("evil.mseffect").exists());
        CHECK_FALSE (folder.getParentDirectory().getChildFile ("evil.mseffect").exists());
        for (const auto& f : root.findChildFiles (juce::File::findFiles, false))
            CHECK (f.getFileName() != "evil.mseffect");
    }

    SECTION ("An oversized preset file and oversized text are ignored")
    {
        juce::String big = "{\"format\":\"mseffect\",\"version\":1,\"effect\":\"mrBritie\",\"name\":\"Huge\",\"description\":\"";
        big += juce::String::repeatedString ("x", 1024 * 1024 + 16);
        big += "\",\"params\":{}}";
        CHECK_FALSE (app::effectPresets::fromJson (big).has_value());
        REQUIRE (folder.getChildFile ("Huge.mseffect").replaceWithText (big));
        app::effectPresets::UserPreset ok;
        ok.type = dsp::EffectType::mrBritie;
        ok.name = "Small";
        REQUIRE (app::effectPresets::save (folder, ok).wasOk());
        const auto listed = app::effectPresets::list (folder);
        REQUIRE (listed.size() == 1);
        CHECK (listed[0].name == "Small");
    }

    SECTION ("Only numeric values are accepted and everything is clamped to the spec range")
    {
        const juce::String text = R"({"format":"mseffect","version":1,"effect":"mrBritie","name":"Mixed","params":{
            "pre_output":"loud","ch_gain":true,"ch_trim":[1,2],"dyn_gain":2.5,"dyn_mix":1e308,"ch_low_gain":-1e308,"lim_thresh":1000,"ch_mid_gain":-999}})";
        const auto p = app::effectPresets::fromJson (text);
        REQUIRE (p.has_value());
        CHECK (p->params.count ("pre_output") == 0);
        CHECK (p->params.count ("ch_gain") == 0);
        CHECK (p->params.count ("ch_trim") == 0);
        CHECK (p->params.count ("dyn_mix") == 0);
        CHECK (p->params.count ("ch_low_gain") == 0);
        REQUIRE (p->params.count ("dyn_gain") == 1);
        CHECK (p->params.at ("dyn_gain") == Approx (2.5f));
        for (const auto& spec : dsp::paramSpecs (dsp::EffectType::mrBritie))
            if (const auto it = p->params.find (spec.id); it != p->params.end())
            {
                CHECK (it->second >= spec.min);
                CHECK (it->second <= spec.max);
            }
        CHECK (p->params.at ("ch_mid_gain") == Approx (-15.0f));
    }

    SECTION ("Saves are atomic (no temp leftovers, replace in place), never write view state, and stay apart from the 41 factory presets")
    {
        app::effectPresets::UserPreset a;
        a.type = dsp::EffectType::mrBritie;
        a.name = "Init / Clean";   // same display name as a factory preset
        a.params = { { "dyn_gain", 3.0f }, { "ch_trim", -2.0f } };
        REQUIRE (app::effectPresets::save (folder, a).wasOk());
        a.params = { { "dyn_gain", 4.0f } };
        REQUIRE (app::effectPresets::save (folder, a).wasOk());

        const auto files = folder.findChildFiles (juce::File::findFiles, false);
        REQUIRE (files.size() == 1);
        CHECK (files[0].hasFileExtension (".mseffect"));
        CHECK (files[0].getFileName().startsWith ("temp_") == false);

        const auto text = files[0].loadFileAsString();
        for (const char* viewState : { "windowScale", "windowX", "windowY", "sidechain", "bypassed" })
            CHECK_FALSE (text.contains (viewState));

        const auto listed = app::effectPresets::listFor (root, dsp::EffectType::mrBritie);
        REQUIRE (listed.size() == 1);
        CHECK (listed[0].params.at ("dyn_gain") == Approx (4.0f));
        CHECK (listed[0].params.count ("ch_trim") == 0);

        const auto& factory = dsp::builtInPresets (dsp::EffectType::mrBritie);
        CHECK (factory.size() == 41);
        CHECK (factory.front().id == "mrBritieInitClean");
        CHECK (dsp::valuesFor (dsp::EffectType::mrBritie, factory.front())[static_cast<size_t> (dsp::paramIndex (dsp::EffectType::mrBritie, "dyn_gain"))] == Approx (0.0f));
    }

    root.deleteRecursively();
}