// End-to-end integration tests for Mr Music Studio v5.1 Routing Workspace (CPU-01..06, WS-01..09, LV-01..03).
#include <Studio.h>
#include <ui/LookAndFeel.h>
#include <views/FloatingStrip.h>
#include <views/RoutingView.h>

#include <ms/model/Routing.h>
#include <ms/model/RoutingLayout.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using namespace ms;

// Minimal FloatingStrip stub so RoutingWorkspaceTests links without the 45-plugin editor stack.
namespace ms::app
{
    void FloatingStrip::show (Studio&, int) {}
}

namespace
{
    struct ScopedJuceGui
    {
        juce::ScopedJuceInitialiser_GUI gui;
        ms::ui::StudioLookAndFeel laf;
        ScopedJuceGui()  { juce::LookAndFeel::setDefaultLookAndFeel (&laf); }
        ~ScopedJuceGui() { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    };

    model::Project buildRoutingTestSong (int numChannels)
    {
        model::Project song;
        song.bpm = 120.0;
        song.mixer.resize (static_cast<size_t> (numChannels + 1));
        song.mixer[0].name = "Master";
        for (int c = 1; c <= numChannels; ++c)
            song.mixer[static_cast<size_t> (c)].name = "Ch " + std::to_string (c);
        if (numChannels >= 6)
        {
            song.mixer[1].name = "Kick";
            song.mixer[2].name = "Snare";
            song.mixer[3].name = "Lead Vocal";
            song.mixer[4].name = "Drum Bus";
            song.mixer[5].name = "Reverb";
            song.mixer[6].name = "Delay";
            (void) model::routing::setOutput (song, 1, 4);
            (void) model::routing::setOutput (song, 2, 4);
            (void) model::routing::addSend (song, 1, 5, 0.5f);
            (void) model::routing::addSend (song, 2, 5, 0.0f);   // static -inf
            song.mixer[2].sends.back().muted = false;
            (void) model::routing::addSend (song, 3, 6, 0.25f);
            song.mixer[3].sends.back().muted = true;             // muted send with underlying level
        }
        return song;
    }
}

TEST_CASE ("Visual routing layout edits, visual groups, rack moves, and their undo/redo trigger ZERO setProject() rebuilds", "[routing][workspace][cpu]")
{
    ScopedJuceGui gui;
    app::Studio studio;
    studio.newSongFrom (buildRoutingTestSong (10), {});

    app::RoutingView view (studio);
    view.setSize (1600, 720);
    view.setVisible (true);
    view.refreshNow();

    const auto builds0 = studio.player().snapshotBuildCount();

    // 1. Move a channel node to negative world coordinates -> 0 setProject rebuilds
    view.startAndCommitNodeMove (1, { -180.0f, -95.0f });
    CHECK (studio.player().snapshotBuildCount() == builds0);
    CHECK (studio.project().mixer[1].routingLayout.placed);

    // 2. Move the Outputs Rack -> 0 setProject rebuilds
    view.startAndCommitRackMove ({ 120.0f, -40.0f });
    CHECK (studio.player().snapshotBuildCount() == builds0);
    CHECK (studio.project().routingView.rackPlaced);

    // 3. Create visual group + collapse + expand -> 0 setProject rebuilds and no extra mixer bus created
    const auto mixerCountBefore = studio.project().mixer.size();
    view.setSelectedNodesForTest ({ 1, 2 });
    REQUIRE (view.createVisualGroupFromSelection ("Drums Visual"));
    CHECK (studio.player().snapshotBuildCount() == builds0);
    CHECK (studio.project().mixer.size() == mixerCountBefore);
    REQUIRE (studio.project().routingView.groups.size() == 1);
    const auto groupId = studio.project().routingView.groups[0].id;

    REQUIRE (view.toggleVisualGroupCollapsed (groupId));
    CHECK (studio.player().snapshotBuildCount() == builds0);
    CHECK (studio.project().routingView.groups[0].collapsed);
    CHECK (view.nodeScreenBounds (1).isEmpty());   // hidden while collapsed

    REQUIRE (view.toggleVisualGroupCollapsed (groupId));
    CHECK (studio.player().snapshotBuildCount() == builds0);
    CHECK_FALSE (studio.project().routingView.groups[0].collapsed);
    CHECK_FALSE (view.nodeScreenBounds (1).isEmpty());

    // 4. Arrange & Reset layout -> 0 setProject rebuilds
    view.arrangeLayout (false);
    CHECK (studio.player().snapshotBuildCount() == builds0);
    view.resetLayoutConfirmed();
    CHECK (studio.player().snapshotBuildCount() == builds0);

    // 5. Undo & Redo across all layout-only steps -> 0 setProject rebuilds!
    int undone = 0;
    while (studio.canUndo())
    {
        REQUIRE (studio.undo());
        ++undone;
    }
    CHECK (undone >= 6);
    CHECK (studio.player().snapshotBuildCount() == builds0);

    // Jump directly forward across layout-only history -> 0 setProject rebuilds!
    const auto hist = studio.history();
    REQUIRE (hist.names.size() > 3);
    REQUIRE (studio.jumpToHistory (hist.names.size() - 1));
    CHECK (studio.player().snapshotBuildCount() == builds0);

    // 6. Real audio edit (volume) DOES trigger setProject once, proving the counter is honest
    studio.checkpoint();
    studio.project().mixer[1].volume = 0.5f;
    studio.changed();
    CHECK (studio.player().snapshotBuildCount() == builds0 + 1);
}

TEST_CASE ("Send badge visibility, unfocused hover-wheel, -inf recovery without unmuting, and live zero-rebuild drags", "[routing][workspace][labels]")
{
    ScopedJuceGui gui;
    app::Studio studio;
    studio.newSongFrom (buildRoutingTestSong (8), {});

    app::RoutingView view (studio);
    view.setSize (1600, 720);
    view.setVisible (true);
    view.refreshNow();

    // On focus mode with nothing selected/hovered: badges are hidden and MUST NOT steal hover-wheel!
    view.setLabelMode (model::RoutingLabelMode::onFocus);
    CHECK (view.visibleSendBadgeCount() == 0);
    CHECK (view.sendBadgeBounds (1, 5).isEmpty());

    // Always mode exposes all send badges cleanly
    view.setLabelMode (model::RoutingLabelMode::always);
    CHECK (view.visibleSendBadgeCount() == 3);
    const auto b15 = view.sendBadgeBounds (1, 5);
    REQUIRE_FALSE (b15.isEmpty());

    // Live send drag on already-active send (1 -> 5) triggers 0 setProject rebuilds!
    const auto buildsBefore = studio.player().snapshotBuildCount();
    view.simulateSendDrag (1, 5, 0.8f, false);
    view.simulateSendDrag (1, 5, 0.35f, true);
    CHECK (studio.player().snapshotBuildCount() == buildsBefore);
    CHECK (studio.project().mixer[1].sends[0].level == Approx (0.35f));

    // Unfocused hover-wheel directly on badge (1 -> 5): pure horizontal scroll ignored, vertical edits level
    const float levelBeforeH = studio.project().mixer[1].sends[0].level;
    view.dispatchWheelAt (b15.getCentre(), 0.0f, 1.0f);
    CHECK (studio.project().mixer[1].sends[0].level == Approx (levelBeforeH));

    view.dispatchWheelAt (b15.getCentre(), 1.0f, 0.0f);
    CHECK (studio.project().mixer[1].sends[0].level > levelBeforeH);

    // Upward wheel on static -inf send (2 -> 5) recovers to positive gain (~-59 dB)
    const auto b25 = view.sendBadgeBounds (2, 5);
    REQUIRE_FALSE (b25.isEmpty());
    REQUIRE (studio.project().mixer[2].sends[0].level == 0.0f);
    view.dispatchWheelAt (b25.getCentre(), 1.0f, 0.0f);
    CHECK (studio.project().mixer[2].sends[0].level > 0.0f);

    // Upward wheel on muted send (3 -> 6) changes stored level WITHOUT unmuting it
    const auto b36 = view.sendBadgeBounds (3, 6);
    REQUIRE_FALSE (b36.isEmpty());
    const float mutedBefore = studio.project().mixer[3].sends[0].level;
    REQUIRE (studio.project().mixer[3].sends[0].muted);
    view.dispatchWheelAt (b36.getCentre(), 1.0f, 0.0f);
    CHECK (studio.project().mixer[3].sends[0].level > mutedBefore);
    CHECK (studio.project().mixer[3].sends[0].muted);
}

TEST_CASE ("Matrix wheel burst key does not collide between (1, 105) and (2, 5)", "[routing][matrix]")
{
    ScopedJuceGui gui;
    app::Studio studio;
    auto song = buildRoutingTestSong (110);
    REQUIRE (model::routing::addSend (song, 1, 105, 0.5f));
    // Channel 2 -> 5 send already exists from buildRoutingTestSong; raise its base level to 0.5f.
    REQUIRE (! song.mixer[2].sends.empty());
    song.mixer[2].sends[0].level = 0.5f;
    studio.newSongFrom (std::move (song), {});

    app::RoutingView view (studio);
    view.setSize (1600, 720);
    view.setVisible (true);
    view.setMatrixMode (true);
    view.refreshNow();

    const auto hist0 = studio.history().names.size();
    view.dispatchMatrixWheelAt (1, 105, 1.0f);
    view.dispatchMatrixWheelAt (2, 5, 1.0f);
    const auto histAfter = studio.history().names.size();

    // Two distinct undo checkpoints — NOT collapsed by legacy row*100+col == 205!
    CHECK (histAfter == hist0 + 2);
}

TEST_CASE ("Factory routing starts off in a bare Studio, and one undo takes all of it back", "[routing][chains][factory]")
{
    ScopedJuceGui gui;
    app::Studio studio;
    CHECK_FALSE (studio.factoryRoutingOn());

    model::Project song;
    const auto kick = model::routing::giveTrackChannel (song, song.addTrack ("Kick"));
    REQUIRE (kick > 0);
    song.roleRules = model::RoleRules::catalog;
    studio.newSongFrom (song, {});
    studio.setFactoryRouting (true);
    CHECK (studio.signalChains().bus ("mix") != nullptr);

    const auto before = studio.project().mixer;
    studio.setUpSignalChains();
    CHECK (model::chains::factoryChannel (studio.project(), "bus.mix") > 0);
    CHECK (studio.project().mixer.size() > before.size());
    REQUIRE (studio.undo());
    CHECK (studio.project().mixer == before);
}

TEST_CASE ("Switching a variant is one undo step, and asking changes nothing", "[routing][chains][factory]")
{
    ScopedJuceGui gui;
    app::Studio studio;
    model::Project song;
    const auto kick = model::routing::giveTrackChannel (song, song.addTrack ("Classical guitar"));
    song.mixer[static_cast<size_t> (kick)].role = "classicalNylon";
    song.roleRules = model::RoleRules::catalog;
    studio.newSongFrom (song, {});
    studio.setFactoryRouting (true);
    studio.setUpSignalChains();
    const auto base = studio.project().mixer;
    REQUIRE (studio.switchChain (kick, { "factory.classicalNylon", "nylonRhythm", {} }).changedSomething());
    const auto rhythm = studio.project().mixer;
    CHECK (rhythm.size() == base.size() + 1);
    REQUIRE (studio.undo());
    CHECK (studio.project().mixer == base);

    studio.project().mixer[static_cast<size_t> (kick)].effects[0].params["lowCut"] = 200.0f;
    const auto edited = studio.project().mixer;
    CHECK (studio.switchChain (kick, { "factory.classicalNylon", "nylonRhythm", {} }).needsYes);
    CHECK (studio.project().mixer == edited);
    REQUIRE (studio.switchChain (kick, { "factory.classicalNylon", "nylonRhythm", {} }, true).changedSomething());
    REQUIRE (studio.undo());
    CHECK (studio.project().mixer == edited);
}

namespace
{
    /** Saves a picture of the view when MS_SHOTS names a folder (reviews only). */
    void shot (app::RoutingView& view, const juce::String& name)
    {
        const auto folder = juce::SystemStats::getEnvironmentVariable ("MS_SHOTS", {});
        if (folder.isEmpty())
            return;
        juce::FileOutputStream out (juce::File (folder).getChildFile (name + ".png"));
        REQUIRE (out.openedOk());
        out.setPosition (0);
        out.truncate();
        juce::PNGImageFormat().writeImageToStream (view.createComponentSnapshot (view.getLocalBounds(), true, 1.5f), out);
    }

    /** Six percussion tracks, added the way the app adds a track. */
    std::vector<int> addPercussion (app::Studio& studio)
    {
        std::vector<int> channels;
        for (const auto* name : { "Shakers", "Tambourines", "Congas", "Bongos", "Claps", "Snaps" })
        {
            const auto before = studio.project().mixer.size();
            const auto c = model::routing::giveTrackChannel (studio.project(), studio.project().addTrack (name));
            REQUIRE (c > 0);
            studio.project().mixer[static_cast<size_t> (c)].name = name;
            studio.autoChainNewChannels (before);
            channels.push_back (c);
        }
        return channels;
    }
}

TEST_CASE ("Six percussion tracks load their chains and share the Percussion bus (ADR-0231)", "[routing][percussion]")
{
    ScopedJuceGui gui;
    app::Studio studio;
    app::RoutingView view (studio);
    view.setSize (1600, 900);
    view.setVisible (true);

    SECTION ("new song")
    {
        studio.setFactoryRouting (true);
        studio.newSong (false);
        const auto channels = addPercussion (studio);
        auto& song = studio.project();
        const auto bus = model::chains::factoryChannel (song, "bus.percussion");
        REQUIRE (bus > 0);
        for (const auto c : channels)
            CHECK (song.mixer[static_cast<size_t> (c)].output == bus);
        CHECK (song.mixer[static_cast<size_t> (bus)].effects.size() == 3);
        view.tidyLayout();
        view.fitAll();
        view.refreshNow();
        shot (view, "new-song-graph");
        view.showLanes();
        view.tick();
        shot (view, "new-song-lanes");
    }

    SECTION ("an earlier song, chain by chain")
    {
        // As in the app today: the setting is on, and the song keeps the original rules.
        studio.setFactoryRouting (true);
        model::Project start;
        REQUIRE (start.roleRules == model::RoleRules::original);
        studio.newSongFrom (start, {});
        const auto channels = addPercussion (studio);
        for (const auto c : channels)   // "Shakers" and "Tambourines" got nothing before
            CHECK_FALSE (studio.project().mixer[static_cast<size_t> (c)].effects.empty());

        view.tidyLayout();
        view.fitAll();
        view.refreshNow();
        shot (view, "earlier-song-before");
        size_t i = 0;
        for (const auto* id : { "factory.shaker", "factory.tambourine", "factory.conga", "factory.bongo", "factory.clap", "factory.snap" })
        {
            INFO (id);
            const auto c = channels[i++];
            // A send the track has already is the user's: it stays, and no new one is added.
            if (const auto had = studio.project().mixer[static_cast<size_t> (c)].sends; ! had.empty())
            {
                REQUIRE (studio.switchChain (c, { id, {}, {} }, true).changedSomething());
                CHECK (studio.project().mixer[static_cast<size_t> (c)].sends == had);
                REQUIRE (studio.undo());
                studio.project().mixer[static_cast<size_t> (c)].sends.clear();   // removed: the chain's own can load
            }
            CHECK (studio.switchChain (c, { id, {}, {} }).needsYes);   // it has effects already
            CHECK_FALSE (studio.switchChain (c, { id, {}, {} }, true).refused);
            const auto m = studio.project().mixer[static_cast<size_t> (c)];
            CHECK (m.factoryChain.chainId == id);
            CHECK (m.effects.size() == app::signalChains::factory().chainFor (std::string (id).substr (8))->inserts.size());
            const auto* chain = app::signalChains::factory().chainFor (std::string (id).substr (8));
            REQUIRE (m.sends.size() == chain->sends.size());
            for (size_t n = 0; n < m.sends.size(); ++n)
            {
                CHECK (m.sends[n].target == model::chains::factoryChannel (studio.project(), "return." + chain->sends[n].returnId));
                CHECK ((m.sends[n].level == 0.0f) == chain->sends[n].isThrow);
            }
            CHECK (studio.project().mixer[static_cast<size_t> (m.output)].name == "Drums bus");   // a chain never moves a routed track
            model::chains::Options routing;
            routing.loadChains = false;
            CHECK_FALSE (studio.switchChain (c, { id, {}, {} }, true, routing).refused);
            CHECK (studio.project().mixer[static_cast<size_t> (c)].output == model::chains::factoryChannel (studio.project(), "bus.percussion"));
        }
        view.tidyLayout();
        view.fitAll();
        view.refreshNow();
        shot (view, "earlier-song-after");
        for (size_t u = 0; u < 13; ++u)
            studio.undo();
        for (const auto c : channels)
            CHECK (studio.project().mixer[static_cast<size_t> (c)].factoryChain.chainId.empty());
    }
}
