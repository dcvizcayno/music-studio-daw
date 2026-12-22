#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <ms/model/Roles.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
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
    REQUIRE (app::guides::find ("recording") != nullptr);
    CHECK (app::guides::find ("recording")->steps.size() >= 2);
    CHECK (app::guides::find ("nope") == nullptr);
    REQUIRE (app::guides::find ("stage") != nullptr);
    REQUIRE (app::guides::find ("frequency") != nullptr);
    REQUIRE (app::guides::find ("synth") != nullptr);
    CHECK (app::guides::find ("synth")->steps.size() == 7);
    CHECK (app::guides::isKnownAction ("openSynth"));
    REQUIRE (app::guides::find ("beat") != nullptr);
    CHECK (app::guides::find ("beat")->steps.size() == 7);
    CHECK (app::guides::isKnownAction ("beatFeel:laidBack"));
    CHECK_FALSE (app::guides::isKnownAction ("beatFeel:nope"));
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

TEST_CASE ("An edited Studio Synth sound survives a save; an unedited one stays a preset", "[synth][songfile]")
{
    auto original = model::Project::createDemo();
    model::Instrument plain, edited;
    plain.id = original.newId();
    plain.name = "Plain";
    plain.preset = "pad";
    edited.id = original.newId();
    edited.name = "Edited";
    edited.preset = "pluck";
    auto patch = model::synth::presetPatch ("pluck");
    patch.unison = 3.0f;
    patch.cutoff = 777.0f;
    patch.lfoTarget = static_cast<float> (model::synth::LfoTarget::pan);
    edited.synth = patch;
    original.instruments.push_back (plain);
    original.instruments.push_back (edited);

    const auto json = app::projectToJson (original);
    model::Project loaded;
    REQUIRE (app::projectFromJson (json, loaded).ok());
    const auto* a = loaded.findInstrument (plain.id);
    const auto* b = loaded.findInstrument (edited.id);
    REQUIRE ((a != nullptr && b != nullptr));
    CHECK_FALSE (a->synth.has_value());
    CHECK (model::synthPatchOf (*a) == model::synth::presetPatch ("pad"));
    REQUIRE (b->synth.has_value());
    for (const auto& param : model::synth::params())   // songs keep six decimals
    {
        INFO (param.id);
        CHECK (std::abs (model::synth::get (*b->synth, param) - model::synth::get (patch, param)) < 1.0e-5f);
    }

    // Values out of range are clamped; missing ones come from the preset.
    auto broken = json.replace ("\"cutoff\": 777.0", "\"cutoff\": 99999.0");
    REQUIRE (app::projectFromJson (broken, loaded).ok());
    CHECK (loaded.findInstrument (edited.id)->synth->cutoff == 20000.0f);
}

TEST_CASE ("The Mr Britie guide parses cleanly with all ten walkthrough steps", "[guides][britie]")
{
    const auto* g = app::guides::find ("mr-britie");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-britie");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 10);
    std::set<std::string> stepIds;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        for (const auto& a : s.actions)
            CHECK (app::guides::isKnownAction (a.id));
        // Guide text stays plain ASCII (no pasted glyphs) and within a readable length.
        const auto plainAscii = [] (const std::string& text)
        {
            for (const unsigned char c : text)
                if (c >= 0x7F || (c < 0x20 && c != '\n'))
                    return false;
            return true;
        };
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() < 2000);
    }
}


TEST_CASE ("The Mr Machinist guide parses cleanly with all eight walkthrough steps", "[guides][machinist]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-machinist");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-machinist");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 8);
    std::set<std::string> stepIds;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.actions.empty());
        const auto plainAscii = [] (const std::string& text)
        {
            for (const unsigned char c : text)
                if (c >= 0x7F || (c < 0x20 && c != '\n'))
                    return false;
            return true;
        };
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() < 700);
    }
    // The older guides are still there.
    CHECK (app::guides::find ("mr-britie") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Boss guide parses cleanly with all seven walkthrough steps", "[guides][boss]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-boss");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-boss");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 7);
    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawBand = false, sawDisplays = false, sawHarmonicRef = false, sawLatency = false, sawKeyboard = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() < 2000);
        // Never leak internal setting keys or raw parameter ids in user-facing guide text.
        for (const char* leaked : { "mrBossDefaultScale", "oversample_4x", "out_db" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("900 Hz-6.5 kHz") != std::string::npos && s.body.find ("250 Hz-3.2 kHz") != std::string::npos)
            sawBand = true;
        if (s.body.find ("Mid Response") != std::string::npos && s.body.find ("Transfer") != std::string::npos
            && s.body.find ("Harmonics") != std::string::npos)
            sawDisplays = true;
        if (s.body.find ("0.7-peak") != std::string::npos && s.body.find ("-60 dB") != std::string::npos)
            sawHarmonicRef = true;
        if (s.body.find ("16 samples") != std::string::npos && s.body.find ("0 samples") != std::string::npos)
            sawLatency = true;
        if (s.body.find ("Shift") != std::string::npos && s.body.find ("Home") != std::string::npos)
            sawKeyboard = true;
    }
    CHECK (sawBand);
    CHECK (sawDisplays);
    CHECK (sawHarmonicRef);
    CHECK (sawLatency);
    CHECK (sawKeyboard);
    // The older guides are still there.
    CHECK (app::guides::find ("mr-machinist") != nullptr);
    CHECK (app::guides::find ("mr-britie") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Fab-pi guide parses cleanly with all eight walkthrough steps", "[guides][fabpi]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-fab-pi");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-fab-pi");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 8);
    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() < 2000);
    }
    // The older guides are still there.
    CHECK (app::guides::find ("mr-boss") != nullptr);
    CHECK (app::guides::find ("mr-machinist") != nullptr);
    CHECK (app::guides::find ("mr-britie") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Soother guide parses cleanly with all eight walkthrough steps and no raw parameter ids", "[guides][soother]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-soother");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-soother");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 8);
    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        // User-visible text never leaks a raw parameter id or a stored setting key.
        for (const char* leaked : { "tiltDetailLo", "tiltAttackHi", "attackMs", "releaseMs", "maxCutDb", "wetTrimDb", "keyMode",
                                    "stereoMode", "lowLatency", "qualityLock", "b01_", "b02_", "mrSoother" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    // The older guides are still there.
    CHECK (app::guides::find ("mr-fab-pi") != nullptr);
    CHECK (app::guides::find ("mr-boss") != nullptr);
    CHECK (app::guides::find ("mr-machinist") != nullptr);
    CHECK (app::guides::find ("mr-britie") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The retired Mr. Vocal Studio guide is no longer bundled in the DAW guide library", "[guides][retired]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    CHECK (app::guides::find ("mr-vocal-studio") == nullptr);
    // The other vocal and effect guides remain bundled and intact.
    CHECK (app::guides::find ("mr-soother") != nullptr);
    CHECK (app::guides::find ("mr-vocal-rider") != nullptr);
    CHECK (app::guides::find ("mr-vocal-pitchtune") != nullptr);
    CHECK (app::guides::find ("mr-fab-pi") != nullptr);
}

TEST_CASE ("The Mr Lovendor guide parses cleanly with all eight walkthrough steps and no raw parameter ids", "[guides][lovendor]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-lovendor");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-lovendor");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 8);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawVocalWf = false, sawKickBassWf = false, sawGuitarPianoWf = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "diPower", "diLevel", "diMix", "ndPower", "ndFrequency",
                                    "ndBoost", "ndOutput", "masterVolume", "mrLovendor" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("V01") != std::string::npos && s.body.find ("V02") != std::string::npos)
            sawVocalWf = true;
        if (s.body.find ("D02") != std::string::npos && s.body.find ("B03") != std::string::npos)
            sawKickBassWf = true;
        if (s.body.find ("G02") != std::string::npos && s.body.find ("K02") != std::string::npos)
            sawGuitarPianoWf = true;
    }
    CHECK (sawVocalWf);
    CHECK (sawKickBassWf);
    CHECK (sawGuitarPianoWf);
    CHECK (app::guides::find ("mr-machinist") != nullptr);
}

TEST_CASE ("The Mr Space Reverb guide parses cleanly and covers Decay/Reflections and Damping vs High cut", "[guides]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-space-reverb");
    REQUIRE (g != nullptr);
    CHECK (g->topic == "mixing");
    CHECK (g->steps.size() == 4);
    std::string body = g->summary;
    for (const auto& s : g->steps)
        body += " " + s.title + " " + s.body;
    CHECK (body.find ("Decay") != std::string::npos);
    CHECK (body.find ("Reflections") != std::string::npos);
    CHECK (body.find ("Damping") != std::string::npos);
    CHECK (body.find ("High cut") != std::string::npos);
}

TEST_CASE ("The Mr Delay guide parses cleanly with all five walkthrough steps and no raw parameter ids", "[guides][delay]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-delay");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-delay");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 5);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "pingPong", "freeTime", "mrDelay" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
}

TEST_CASE ("The Mr Chorus guide parses cleanly with all four walkthrough steps", "[guides][chorus]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-chorus");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-chorus");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 4);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool mentionsLink = false, mentionsHalfDry = false, mentionsPhase = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        if (s.body.find ("linked") != std::string::npos || s.body.find ("link") != std::string::npos)
            mentionsLink = true;
        if (s.body.find ("100% Mix") != std::string::npos && s.body.find ("half") != std::string::npos)
            mentionsHalfDry = true;
        if (s.body.find ("phase") != std::string::npos && s.body.find ("Response") != std::string::npos)
            mentionsPhase = true;
    }
    CHECK (mentionsLink);
    CHECK (mentionsHalfDry);
    CHECK (mentionsPhase);
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
}

TEST_CASE ("The Mr Doubler guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][doubler]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-doubler");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-doubler");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "timeL", "detuneL", "timeR", "detuneR", "wetHpf", "monoCheck", "mrDoubler" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Flanger guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][flanger]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-flanger");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-flanger");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawSweep = false, sawXy = false, sawFeedbackSign = false, sawSync = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "syncRate", "delayMs", "phaseDeg", "mrFlanger" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("Sweep") != std::string::npos) sawSweep = true;
        if (s.body.find ("X/Y") != std::string::npos) sawXy = true;
        if (s.body.find ("Negative") != std::string::npos && s.body.find ("Positive") != std::string::npos) sawFeedbackSign = true;
        if (s.body.find ("0.125 Hz") != std::string::npos) sawSync = true;
    }
    CHECK (sawSweep);
    CHECK (sawXy);
    CHECK (sawFeedbackSign);
    CHECK (sawSync);
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Tremolo guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][tremolo]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-tremolo");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-tremolo");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "syncRate", "phaseDeg", "outputDb", "mrTremolo" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Phaser guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][phaser]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-phaser");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-phaser");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
    }
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Saturator guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][saturator]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-saturator");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-saturator");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "mrSaturator", "oversample" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Tape guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mrTape]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-tape");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-tape");
    CHECK (g->topic == "mixing");
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    std::string combined = g->title + " " + g->summary;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        combined += " " + s.title + " " + s.body;
        for (const char* leaked : { "driveDb", "bumpDb", "hfRollHz", "wowFlutter", "noiseOn", "outputDb" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (combined.find ("55") != std::string::npos);
    CHECK (combined.find ("85") != std::string::npos);
    CHECK (combined.find ("120") != std::string::npos);
    CHECK (combined.find ("16-sample") != std::string::npos);
    CHECK (combined.find ("0 VU = -18 dBFS") != std::string::npos);
    CHECK (combined.find ("Oxide Red") != std::string::npos);
}


TEST_CASE ("The Mr Pitch Shifter guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][pitchShift]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-pitch-shifter");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-pitch-shifter");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawGraphModes = false, sawTargetVsMeasured = false, sawXyReset = false, sawShortcuts = false, sawWindowTradeoffs = false, sawMonophonic = false, sawTabler = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "pitchShift", "mrPitchShift" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("Pitch") != std::string::npos && s.body.find ("Spectrum") != std::string::npos) sawGraphModes = true;
        if (s.body.find ("target") != std::string::npos && s.body.find ("measured") != std::string::npos) sawTargetVsMeasured = true;
        if (s.body.find ("XY") != std::string::npos && s.body.find ("Reset") != std::string::npos) sawXyReset = true;
        if (s.body.find ("shortcuts") != std::string::npos) sawShortcuts = true;
        if (s.body.find ("Window") != std::string::npos && s.body.find ("Shorter") != std::string::npos) sawWindowTradeoffs = true;
        if (s.body.find ("monophonic") != std::string::npos) sawMonophonic = true;
        if (s.body.find ("Tabler") != std::string::npos) sawTabler = true;
    }
    CHECK (sawGraphModes);
    CHECK (sawTargetVsMeasured);
    CHECK (sawXyReset);
    CHECK (sawShortcuts);
    CHECK (sawWindowTradeoffs);
    CHECK (sawMonophonic);
    CHECK (sawTabler);
    CHECK (app::guides::find ("mr-saturator") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Amp guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mrAmp]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-amp");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-amp");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawDualScales = false, sawHold = false, sawHandles = false, sawIrFallback = false, sawLatency = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "inputDb", "cabModel", "cabBypass", "oversample", "outputDb",
                                    "cabMode", "irBlend", "irAlign", "irTrimDb", "mrAmp" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("-18 to +18 dB") != std::string::npos && s.body.find ("-90 to 0 dBFS") != std::string::npos)
            sawDualScales = true;
        if (s.body.find ("Hold") != std::string::npos && s.body.find ("In") != std::string::npos && s.body.find ("Out") != std::string::npos)
            sawHold = true;
        if (s.body.find ("115 Hz") != std::string::npos && s.body.find ("580 Hz") != std::string::npos && s.body.find ("2.6 kHz") != std::string::npos)
            sawHandles = true;
        if (s.body.find ("User IR") != std::string::npos && s.body.find ("Tone only") != std::string::npos)
            sawIrFallback = true;
        if (s.body.find ("16 samples") != std::string::npos && s.body.find ("0 samples") != std::string::npos)
            sawLatency = true;
    }
    CHECK (sawDualScales);
    CHECK (sawHold);
    CHECK (sawHandles);
    CHECK (sawIrFallback);
    CHECK (sawLatency);
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr De-esser guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][deesser]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-de-esser");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-de-esser");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "deEsser", "hz0", "depth0", "shape0" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-saturator") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Denoise guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mrDenoise]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-denoise");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-denoise");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool mentionsAtten = false, mentionsNoiseOnly = false, mentionsBias = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "reductionDb", "outputDb", "noiseOnly", "hissOn", "bias0", "mrDenoise" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("ATTEN") != std::string::npos) mentionsAtten = true;
        if (s.body.find ("Noise only") != std::string::npos) mentionsNoiseOnly = true;
        if (s.body.find ("Threshold") != std::string::npos && s.body.find ("Reduction") != std::string::npos) mentionsBias = true;
    }
    CHECK (mentionsAtten);
    CHECK (mentionsNoiseOnly);
    CHECK (mentionsBias);
    CHECK (app::guides::find ("mr-saturator") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Vocal Rider guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mrVocalRider]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-vocal-rider");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-vocal-rider");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "rideGain", "maxUp", "maxDown", "pauseThresh", "breathProtect", "outputDb", "musicSense", "mrVocalRider" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr EQ guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mreq]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-eq");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-eq");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "b4range", "b1threshold", "loSlope", "hiSlope" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-saturator") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Compressor guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][compressor][mrCompressor]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-compressor");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-compressor");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawVu = false, sawSidechain = false, sawLimit = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "mrCompressor", "gainReductionDb", "writeSeq" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("GR VU") != std::string::npos) sawVu = true;
        if (s.body.find ("Sidechain") != std::string::npos || s.body.find ("sidechain") != std::string::npos) sawSidechain = true;
        if (s.body.find ("Limit") != std::string::npos) sawLimit = true;
    }
    CHECK (sawVu);
    CHECK (sawSidechain);
    CHECK (sawLimit);
    CHECK (app::guides::find ("mr-saturator") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Utility guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][utility]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-utility");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-utility");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "gainDb", "invertL", "invertR", "swapLR", "delayMs", "bandMode",
                                    "band1Width", "band1On", "split1", "mrUtility" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-saturator") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Reverb guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][reverb]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-reverb");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-reverb");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 600);
        for (const char* leaked : { "decayLowHz", "postLowHz", "diffFreq", "diffGain", "earlyWidth", "inputHP", "inputLP", "modHz" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (app::guides::find ("mr-space-reverb") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Tuner guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][tuner]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-tuner");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-tuner");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawStrobe = false, sawTrail = false, sawTargets = false, sawMute = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 550);
        for (const char* leaked : { "refHz", "mrTuner", "mrTunerDefaultScale" })
            CHECK (s.body.find (leaked) == std::string::npos);
        if (s.body.find ("Strobe") != std::string::npos) sawStrobe = true;
        if (s.body.find ("Pitch Trail") != std::string::npos) sawTrail = true;
        if (s.body.find ("Ukulele") != std::string::npos) sawTargets = true;
        if (s.body.find ("5 ms") != std::string::npos) sawMute = true;
    }
    CHECK (sawStrobe);
    CHECK (sawTrail);
    CHECK (sawTargets);
    CHECK (sawMute);
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Tone EQ guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mrToneEq]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-tone-eq");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-tone-eq");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool mentionsSpectrumScale = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 700);
        if (s.body.find ("-90 to 0 dBFS") != std::string::npos)
            mentionsSpectrumScale = true;
        for (const char* leaked : { "lowGain", "lowFreq", "highFreq", "highGain", "mrToneEq" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (mentionsSpectrumScale);
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Studio EQ guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][studioEq]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-studio-eq");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-studio-eq");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool mentionsGain = false;
    bool mentionsLinearDelay = false;
    bool mentionsResonanceDelay = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 700);
        if (s.body.find ("-18 to +18 dB") != std::string::npos)
            mentionsGain = true;
        if (s.body.find ("4352") != std::string::npos)
            mentionsLinearDelay = true;
        if (s.body.find ("1024") != std::string::npos)
            mentionsResonanceDelay = true;
        for (const char* leaked : { "lowCut", "highCut", "b1Shape", "dynFreq", "hearChange", "matchLevel", "linearPhase", "resEnabled", "studioEq" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (mentionsGain);
    CHECK (mentionsLinearDelay);
    CHECK (mentionsResonanceDelay);
    CHECK (app::guides::find ("mr-lovendor") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}


TEST_CASE ("The Mr Spectral Delay guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mrSpectralDelay]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-spectral-delay");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-spectral-delay");
    CHECK (g->topic == "mixing");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawEchoes = false, sawOverallGain = false, sawCrossovers = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 700);
        if (s.body.find ("Echoes") != std::string::npos) sawEchoes = true;
        if (s.body.find ("Overall Gain") != std::string::npos) sawOverallGain = true;
        if (s.body.find ("120 Hz") != std::string::npos) sawCrossovers = true;
        for (const char* leaked : { "outputGainDb", "lowMidHz", "midHighHz", "tailPolicy", "mrSpectralDelay" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (sawEchoes);
    CHECK (sawOverallGain);
    CHECK (sawCrossovers);
    CHECK (app::guides::find ("mr-tone-eq") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}

TEST_CASE ("The Mr Vocal PitchTune guide parses cleanly with all six walkthrough steps and no raw parameter ids", "[guides][mrAutoPitch]")
{
    CHECK (app::guides::builtIn().size() == 36);
    CHECK (app::guides::builtInFiles().size() == 36);
    const auto* g = app::guides::find ("mr-vocal-pitchtune");
    REQUIRE (g != nullptr);
    CHECK (g->id == "mr-vocal-pitchtune");
    CHECK_FALSE (g->title.empty());
    CHECK_FALSE (g->summary.empty());
    REQUIRE (g->steps.size() == 6);

    std::set<std::string> stepIds;
    const auto plainAscii = [] (const std::string& text)
    {
        for (const unsigned char c : text)
            if (c >= 0x7F || (c < 0x20 && c != '\n'))
                return false;
        return true;
    };
    CHECK (plainAscii (g->title));
    CHECK (plainAscii (g->summary));
    bool sawKeyboard = false, sawMeter = false, sawNoteEditor = false;
    for (const auto& s : g->steps)
    {
        INFO (s.id);
        CHECK_FALSE (s.id.empty());
        CHECK (stepIds.insert (s.id).second);
        CHECK_FALSE (s.title.empty());
        CHECK_FALSE (s.body.empty());
        CHECK (s.check == "manual");
        CHECK (model::guides::isKnownCheck (s.check));
        CHECK (app::guides::isKnownView (s.showMe));
        CHECK (s.showMe == "mixer");
        CHECK (s.actions.empty());
        CHECK (plainAscii (s.title));
        CHECK (plainAscii (s.body));
        CHECK (s.body.size() <= 700);
        if (s.body.find ("37 keys") != std::string::npos) sawKeyboard = true;
        if (s.body.find ("+/-100 cent") != std::string::npos) sawMeter = true;
        if (s.body.find ("Open Note Editor") != std::string::npos) sawNoteEditor = true;
        for (const char* leaked : { "vocalProfile", "voiceRange", "retuneMs", "followSongKey", "mrAutoPitch" })
            CHECK (s.body.find (leaked) == std::string::npos);
    }
    CHECK (sawKeyboard);
    CHECK (sawMeter);
    CHECK (sawNoteEditor);
    CHECK (app::guides::find ("mr-tuner") != nullptr);
    CHECK (app::guides::find ("mastering") != nullptr);
}
