#include "StageTemplates.h"

#include <ms/model/Routing.h>
#include <ms/model/Stage.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace ms;
using Catch::Approx;

namespace
{
    int channelFor (model::Project& p, const std::string& name)
    {
        return model::routing::giveTrackChannel (p, p.addTrack (name));
    }
}

TEST_CASE ("A Stage template captures places by role and fits another song", "[stage][templates]")
{
    model::Project a;
    const auto vox = channelFor (a, "Lead vox");
    const auto gtr1 = channelFor (a, "Electric gtr");
    const auto gtr2 = channelFor (a, "Electric gtr 2");
    const auto plain = channelFor (a, "Audio 9");   // no role
    REQUIRE (model::stage::place (a, vox, { 0.0f, 0.1f }));
    REQUIRE (model::stage::place (a, gtr1, { -0.8f, 0.4f }));
    REQUIRE (model::stage::place (a, gtr2, { 0.7f, 0.5f }));
    REQUIRE (model::stage::place (a, plain, { 0.3f, 0.3f }));
    const auto t = model::stage::capture (a, "Live");
    CHECK (t.places.size() == 3);   // the channel with no role is not stored

    model::Project b;
    const auto bGtr1 = channelFor (b, "Rhythm guitar");
    const auto bGtr2 = channelFor (b, "Guitar 2");
    const auto bGtr3 = channelFor (b, "Guitar 3");
    const auto bVox = channelFor (b, "Vocal");
    const auto bKeys = channelFor (b, "Keys");
    CHECK (model::stage::applyTemplate (b, t) == 4);
    CHECK (model::stage::placementOf (b, bVox).depth == Approx (0.1f).margin (0.01f));
    CHECK (model::stage::placementOf (b, bGtr1).angle == Approx (-0.8f).margin (0.01f));
    CHECK (model::stage::placementOf (b, bGtr2).angle == Approx (0.7f).margin (0.01f));
    CHECK (model::stage::placementOf (b, bGtr3).angle == Approx (-0.7f).margin (0.01f));   // past the stored places: mirrored
    CHECK_FALSE (model::stage::isPlaced (b, bKeys));   // no keys place in the template

    model::Project empty;
    CHECK (model::stage::applyTemplate (empty, t) == 0);
    CHECK (model::stage::defaultTemplate().places.size() > 20);
}

TEST_CASE ("Stage templates save, list, load, duplicate and refuse Default", "[stage][templates]")
{
    const auto folder = juce::File::createTempFile ("stage");
    model::stage::Template t { "Live", { { "leadVocal", { 0.0f, 0.1f } }, { "kick", { 0.0f, 0.2f } } } };
    REQUIRE (app::stageTemplates::save (folder, t).wasOk());
    CHECK (app::stageTemplates::save (folder, { "Default", {} }).failed());
    auto files = app::stageTemplates::list (folder);
    REQUIRE (files.size() == 1);
    model::stage::Template back;
    REQUIRE (app::stageTemplates::load (files[0], back));
    CHECK (back.name == "Live");
    REQUIRE (back.places.size() == 2);
    CHECK (back.places[1].place.depth == Approx (0.2f));

    const auto copy = app::stageTemplates::duplicate (folder, files[0]);
    CHECK (copy.getFileNameWithoutExtension() == "Live 2");
    CHECK (app::stageTemplates::freeName (folder, "Live 2") == "Live 3");
    CHECK (app::stageTemplates::freeName (folder, "default") == "default 2");
    CHECK (app::stageTemplates::list (folder).size() == 2);

    model::stage::Template junk;
    CHECK_FALSE (app::stageTemplates::fromJson ("{\"format\":\"other\"}", junk));
    CHECK (app::stageTemplates::fromJson (R"({"format":"msstage","name":"X","places":[{"role":"nope","angle":0,"depth":0},{"role":"kick","angle":5,"depth":0},{"role":"kick","angle":0.5,"depth":0.5}]})", junk));
    CHECK (junk.places.size() == 1);
    (void) folder.deleteRecursively();
}
