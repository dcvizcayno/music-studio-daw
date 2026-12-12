#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <ms/model/Roles.h>

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace ms;

TEST_CASE ("Every built-in guide reads cleanly", "[guides]")
{
    const auto files = app::guides::builtInFiles();
    REQUIRE_FALSE (files.empty());
    std::set<std::string> ids;
    for (const auto& [name, json] : files)
    {
        INFO (name.toStdString());
        model::guides::Guide g;
        const auto error = app::guides::parse (json, g);
        CHECK (error.toStdString() == "");
        CHECK (ids.insert (g.id).second);
        CHECK_FALSE (g.summary.empty());
        for (const auto& s : g.steps)
        {
            CHECK_FALSE (s.body.empty());
            CHECK (model::guides::isKnownCheck (s.check));
            CHECK (app::guides::isKnownView (s.showMe));
            for (const auto& a : s.actions)
                CHECK (app::guides::isKnownAction (a.id));
        }
    }
    CHECK (app::guides::builtIn().size() == files.size());
    REQUIRE (app::guides::find ("mastering") != nullptr);
    CHECK (app::guides::find ("mastering")->steps.size() == 7);
    CHECK (app::guides::find ("nope") == nullptr);
    REQUIRE (app::guides::find ("stage") != nullptr);
    REQUIRE (app::guides::find ("frequency") != nullptr);
    CHECK_FALSE (app::guides::isKnownAction ("addMasterEffect:reverb"));
    CHECK_FALSE (app::guides::isKnownView ("nowhere"));
}

TEST_CASE ("Broken guide files are refused with a reason", "[guides]")
{
    model::guides::Guide g;
    CHECK (app::guides::parse ("{", g).isNotEmpty());
    CHECK (app::guides::parse ("[]", g).isNotEmpty());
    CHECK (app::guides::parse (R"({"id":"x","title":"X","steps":[]})", g).isNotEmpty());
    CHECK (app::guides::parse (R"({"id":"x","title":"X","steps":[{"id":"a","title":"A","check":"bogus"}]})", g).contains ("unknown check"));
    CHECK (app::guides::parse (R"({"id":"x","title":"X","steps":[{"id":"a","title":"A"},{"id":"a","title":"B"}]})", g).contains ("share"));
    CHECK (app::guides::parse (R"({"id":"x","title":"X","steps":[{"id":"a","title":"A","actions":[{"id":"go"}]}]})", g).isNotEmpty());
    REQUIRE (app::guides::parse (R"({"id":"x","title":"X","steps":[{"id":"a","title":"A","check":"hasRole:kick","actions":[{"id":"go","label":"Go"}]}]})", g).isEmpty());
    CHECK (g.steps.front().actions.front().label == "Go");
}

TEST_CASE ("Channel roles and guide ticks survive a save", "[guides][songfile]")
{
    auto original = model::Project::createDemo();
    original.mixer[1].role = "leadVocal";
    original.mixer[1].stageDepth = 0.25f;
    original.guideTicks["mastering"] = { "listen", "verify" };
    const auto json = app::projectToJson (original);
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    CHECK (loaded.mixer[1].role == "leadVocal");
    CHECK (loaded.mixer[2].role.empty());
    CHECK (loaded.mixer[1].stageDepth == 0.25f);   // Stage depth (ADR-0079); never placed stays -1
    CHECK (loaded.mixer[2].stageDepth == -1.0f);
    CHECK (loaded.guideTicks == original.guideTicks);

    // A role this version does not know is dropped, so the channel falls back to a guess.
    auto edited = json.replace ("\"leadVocal\"", "\"kazooSection\"");
    REQUIRE (app::projectFromJson (edited, loaded).ok());
    CHECK (loaded.mixer[1].role.empty());
}
