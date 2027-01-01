#include "ProjectFile.h"
#include "Studio.h"
#include "views/ChainSwitchPanel.h"

#include <ms/model/Routing.h>
#include <ms/model/SignalChains.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <set>

using namespace ms;
using app::ChainSwitchPanel;

// These tests never write a chains file: the user's folder is only read.
namespace
{
    int part (model::Project& p, const char* name, const char* role)
    {
        const auto c = model::routing::giveTrackChannel (p, p.addTrack (name));
        p.mixer[static_cast<size_t> (c)].role = role;
        return c;
    }

    /** A trumpet from the instrument list, on a channel of its own, as the picker adds it. */
    const model::MixerChannel& addTrumpet (app::Studio& studio)
    {
        auto& song = studio.project();
        const auto before = song.mixer.size();
        const auto id = song.addInstrument ("Trumpet", model::InstrumentKind::soundfont);
        song.findInstrument (id)->program = 56;
        const auto c = song.findInstrument (id)->mixerChannel;
        REQUIRE (c == static_cast<int> (before));
        studio.autoChainNewChannels (before);
        return song.mixer.at (static_cast<size_t> (c));
    }

    struct Rig
    {
        juce::ScopedJuceInitialiser_GUI gui;
        app::Studio studio;
        int kick = 0, bass = 0, lead = 0, nylon = 0;
        std::unique_ptr<ChainSwitchPanel> panel;
        bool closed = false;

        Rig()
        {
            model::Project song;
            kick = part (song, "Kick", "kick");
            bass = part (song, "Bass guitar", "bass");
            lead = part (song, "Lead vocal", "leadVocal");
            nylon = part (song, "Nylon", "classicalNylon");
            studio.newSongFrom (song, {});
            studio.setFactoryRouting (true);
            for (const auto& [c, id] : { std::pair { kick, "factory.kick" }, { bass, "factory.bass" }, { lead, "factory.leadVocal" }, { nylon, "factory.classicalNylon" } })
                REQUIRE (studio.switchChain (c, { id, {}, {} }, true).changedSomething());
            panel = std::make_unique<ChainSwitchPanel> (studio);
            panel->onClose = [this] { closed = true; };
            panel->setSize (900, 420);
        }

        void open (int c) { panel->open (c); panel->setVisible (true); closed = false; }
        void click() { panel->apply(); }
    };
}

TEST_CASE ("The chain panel previews without touching the song, and one undo takes Apply back", "[chains][factory][view]")
{
    Rig rig;
    const auto before = rig.studio.project().mixer;
    rig.open (rig.nylon);
    CHECK (rig.panel->spokenText().contains ("This is what the channel has now."));
    CHECK_FALSE (rig.panel->canApply());

    rig.panel->choose ("factory.classicalNylon", "nylonRhythm");
    CHECK (rig.panel->canApply());
    CHECK (rig.panel->spokenText().contains ("Nothing of yours is replaced."));
    CHECK (rig.studio.project().mixer == before);

    CHECK (rig.panel->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK (rig.closed);
    CHECK (rig.studio.project().mixer == before);

    rig.open (rig.nylon);
    rig.panel->choose ("factory.classicalNylon", "nylonRhythm");
    rig.click();
    CHECK (rig.closed);
    CHECK_FALSE (rig.studio.project().mixer == before);
    REQUIRE (rig.studio.undo());
    CHECK (rig.studio.project().mixer == before);
}

TEST_CASE ("The chain panel lists the user's edits, keys and PitchTune advice", "[chains][factory][view]")
{
    Rig rig;
    rig.studio.project().mixer[static_cast<size_t> (rig.nylon)].effects[0].params["lowCut"] = 200.0f;
    rig.open (rig.nylon);
    rig.panel->choose ("factory.classicalNylon", "nylonRhythm");
    CHECK (rig.panel->spokenText().contains ("REPLACES YOUR CHANGES"));

    rig.open (rig.bass);
    rig.panel->choose ("factory.bass", "gentleKickDuck");
    CHECK (rig.panel->spokenText().contains ("needs a Kick key, off"));
    rig.panel->chooseKey ("kick", rig.kick);
    CHECK (rig.panel->spokenText().contains ("keyed by Kick, on"));

    rig.open (rig.lead);
    CHECK (rig.panel->spokenText().contains ("Set the song key first."));
    rig.studio.setSongKey (model::scale::SongKey {});
    CHECK (rig.panel->spokenText().contains ("Ready. Turn on after checking a single voice."));
    for (const auto& e : rig.studio.project().mixer[static_cast<size_t> (rig.lead)].effects)
        if (e.type == "mrAutoPitch")
            CHECK (e.bypassed);
}

TEST_CASE ("The chain panel offers only what works on the channel, at any size", "[chains][factory][view]")
{
    Rig rig;
    const auto& song = rig.studio.project();
    CHECK_FALSE (ChainSwitchPanel::worksOn (song, 0));
    CHECK_FALSE (ChainSwitchPanel::worksOn (song, model::chains::factoryChannel (song, "bus.mix")));
    CHECK (ChainSwitchPanel::worksOn (song, rig.kick));
    CHECK_FALSE (ChainSwitchPanel::worksOn (song, 9999));

    rig.open (rig.bass);
    rig.panel->choose ("factory.bass", "gentleKickDuck");
    for (const auto width : { 360, 520, 900, 1800 })
    {
        rig.panel->setSize (width, 300);
        for (auto* child : rig.panel->getChildren())
            if (child->isVisible() && dynamic_cast<juce::Label*> (child) == nullptr)
            {
                INFO (width << " " << child->getTitle());
                CHECK (rig.panel->getLocalBounds().contains (child->getBounds()));
                CHECK (child->getHeight() >= 24);
                for (auto* other : rig.panel->getChildren())
                    if (other != child && other->isVisible() && dynamic_cast<juce::Label*> (other) == nullptr)
                        CHECK_FALSE (child->getBounds().intersects (other->getBounds()));
            }
    }
}

TEST_CASE ("New songs use the new roles only while factory routing is on", "[chains][factory][view]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    app::Studio studio;
    studio.newSong (false, {});
    CHECK (studio.project().roleRules == model::RoleRules::original);
    studio.setFactoryRouting (true);
    CHECK (studio.project().roleRules == model::RoleRules::original);   // the open song keeps its rules
    studio.newSong (false, {});
    CHECK (studio.project().roleRules == model::RoleRules::catalog);
    studio.newSong (true, {});
    CHECK (studio.project().roleRules == model::RoleRules::catalog);   // the demo is a new song too
    CHECK (studio.newSongRules() == model::RoleRules::catalog);        // Basic and the first song use this

    // Off again: new songs and new channels are as before.
    studio.setFactoryRouting (false);
    CHECK (studio.newSongRules() == model::RoleRules::original);
    studio.newSong (false, {});
    CHECK (studio.project().roleRules == model::RoleRules::original);
    CHECK (addTrumpet (studio).factoryChain.empty());
}

TEST_CASE ("The app turns factory routing on unless the user turned it off", "[chains][factory][view]")
{
    STATIC_REQUIRE (app::Studio::factoryRoutingByDefault);
}

TEST_CASE ("A new song's new channel gets the factory chain", "[chains][factory][view]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    app::Studio studio;
    studio.setFactoryRouting (true);
    studio.newSong (false, {});
    CHECK (addTrumpet (studio).factoryChain.chainId == "factory.trumpets");
    CHECK (model::chains::factoryChannel (studio.project(), "bus.mix") > 0);
}

TEST_CASE ("An earlier song keeps its format and its chains while factory routing is on", "[chains][factory][view]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    app::Studio studio;
    studio.setFactoryRouting (true);
    const auto folder = juce::File (juce::String::fromUTF8 (MS_SOURCE_DIR)).getChildFile ("tests/fixtures/factory-routing");
    for (const auto* name : { "chosen-roles", "custom-routing", "guessed-roles", "missing-plugin", "shared-channels" })
    {
        INFO (name);
        model::Project song;
        REQUIRE (app::loadProject (folder.getChildFile (juce::String (name) + ".mssong"), song).ok());
        const auto saved = app::projectToJson (song);
        const auto info = song.info;
        studio.newSongFrom (song, info);
        CHECK (studio.project().roleRules == model::RoleRules::original);
        CHECK (studio.project().mixer == song.mixer);   // opening it changes nothing

        const auto& added = addTrumpet (studio);
        CHECK (added.factoryChain.empty());
        CHECK_FALSE (added.effects.empty());            // the earlier brass chain, as before
        const auto& now = studio.project().mixer;
        for (size_t c = 0; c < song.mixer.size(); ++c)
            CHECK (now[c] == song.mixer[c]);
        for (const auto& m : now)
            CHECK (m.factoryId.empty());
        // The version line is the same, so the build that made the song still opens it.
        const auto version = [] (const juce::String& json) { return static_cast<int> (juce::JSON::parse (json)["version"]); };
        CHECK (version (saved) == 3);
        CHECK (version (app::projectToJson (studio.project())) == 3);
    }

    // A factory chain is still there for the asking.
    const auto last = static_cast<int> (studio.project().mixer.size()) - 1;
    const auto before = studio.project().mixer;
    REQUIRE (studio.switchChain (last, { "factory.trumpets", {}, {} }, true).changedSomething());
    REQUIRE (studio.undo());
    CHECK (studio.project().mixer == before);
}

TEST_CASE ("A switch that removes an unused return keeps hold of its own channel", "[chains][factory][view]")
{
    // The second nylon comes after the return both of them use, so it moves down when the return goes.
    juce::ScopedJuceInitialiser_GUI gui;
    app::Studio studio;
    model::Project song;
    const auto first = part (song, "Nylon one", "classicalNylon");
    studio.newSongFrom (song, {});
    studio.setFactoryRouting (true);
    REQUIRE (studio.switchChain (first, { "factory.classicalNylon", {}, {} }, true).changedSomething());
    auto two = studio.project();
    const auto second = part (two, "Nylon two", "classicalNylon");
    studio.newSongFrom (two, {});
    REQUIRE (studio.switchChain (second, { "factory.classicalNylon", {}, {} }, true).changedSomething());
    REQUIRE (studio.switchChain (first, { "factory.kick", {}, {} }, true).changedSomething());
    REQUIRE (second < static_cast<int> (studio.project().mixer.size()));
    REQUIRE (studio.project().mixer[static_cast<size_t> (second)].name == "Nylon two");

    const auto preview = studio.previewSwitch (second, { "factory.kick", {}, {} }, {});
    REQUIRE_FALSE (preview.report.refused);
    REQUIRE (preview.report.chained.size() == 1);
    const auto moved = preview.report.chained.front();
    CHECK (moved < second);   // the case this test is for
    CHECK (preview.after.mixer.at (static_cast<size_t> (moved)).name == "Nylon two");
    for (const auto c : preview.report.busesMade)
        CHECK_FALSE (preview.after.mixer.at (static_cast<size_t> (c)).factoryId.empty());

    ChainSwitchPanel panel (studio);
    int selected = -1;
    panel.onApplied = [&selected] (int c) { selected = c; };
    panel.setSize (900, 420);
    panel.open (second);
    panel.choose ("factory.kick");
    // The preview reads the channel where it is afterwards. It keeps its group: only a first chain sets one.
    CHECK (panel.spokenText().contains ("6  Mr Soft clipper, on"));
    CHECK (panel.spokenText().contains ("Sends to Parallel drum crush, silent"));
    REQUIRE (panel.canApply());
    panel.apply();
    CHECK (selected == moved);
    CHECK (studio.project().mixer.at (static_cast<size_t> (selected)).name == "Nylon two");
}

TEST_CASE ("The new roles are tried on a copy, and the open song and its file stay", "[chains][factory][view]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    app::Studio studio;
    model::Project song;
    const auto id = song.addInstrument ("Trumpet", model::InstrumentKind::soundfont);
    song.findInstrument (id)->program = 56;
    studio.newSongFrom (song, {});
    const auto changes = studio.newRoleChanges();
    REQUIRE (changes.size() == 1);
    CHECK (changes[0].contains ("Brass becomes Trumpets"));

    const juce::TemporaryFile temp (".mssong");
    REQUIRE (studio.saveCopyWithNewRoles (temp.getFile()).ok());
    CHECK (studio.project().roleRules == model::RoleRules::original);
    CHECK (studio.file() == juce::File());
    const auto text = temp.getFile().loadFileAsString();
    CHECK (text.contains ("\"roleRules\": 2"));
    CHECK_FALSE (studio.saveCopyWithNewRoles (temp.getFile()).ok());   // never over a file that exists
    CHECK (temp.getFile().loadFileAsString() == text);
}

TEST_CASE ("The chain panel loads the percussion chains in an earlier song (ADR-0231)", "[chains][factory][view][percussion]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    app::Studio studio;
    studio.setFactoryRouting (true);
    model::Project song;
    REQUIRE (song.roleRules == model::RoleRules::original);
    const auto c = model::routing::giveTrackChannel (song, song.addTrack ("Shakers"));
    song.mixer[static_cast<size_t> (c)].name = "Shakers";
    studio.newSongFrom (song, {});
    ChainSwitchPanel panel (studio);
    panel.setSize (900, 420);
    panel.open (c);
    panel.setVisible (true);

    std::set<juce::String> offered;
    for (auto* child : panel.getChildren())
        if (auto* box = dynamic_cast<juce::ComboBox*> (child))
            for (int i = 0; i < box->getNumItems(); ++i)
                offered.insert (box->getItemText (i));
    for (const auto* name : { "Shaker", "Tambourine", "Conga", "Bongo", "Clap", "Snap" })
    {
        INFO (name);
        CHECK (std::any_of (offered.begin(), offered.end(), [name] (const juce::String& s) { return s.startsWith (name); }));
    }

    panel.choose ("factory.shaker", {});
    panel.apply();
    const auto& m = studio.project().mixer[static_cast<size_t> (c)];
    CHECK (m.factoryChain.chainId == "factory.shaker");
    CHECK (m.effects.size() == 4);
    CHECK (m.output == model::chains::factoryChannel (studio.project(), "bus.percussion"));
    CHECK (m.sends.size() == 1);
}
