#include <SessionRecovery.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms;

namespace
{
    struct TempFolder
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-recovery-test-" + juce::Uuid().toDashedString());
        ~TempFolder() { dir.deleteRecursively(); }
    };
}

TEST_CASE ("A live session's autosave is never offered as an orphan", "[recovery]")
{
    TempFolder tmp;
    app::SessionRecovery first (tmp.dir), second (tmp.dir);
    REQUIRE (first.save (model::Project::createDemo(), {}).ok());
    CHECK (first.hasSavedCopy());
    CHECK (first.lastSaved().toMilliseconds() > 0);
    CHECK (first.orphans().empty());   // its own file
    CHECK (second.orphans().empty());  // a sibling window in this process, still running
    first.discard();
}

TEST_CASE ("A session that ends without discarding leaves a recoverable song", "[recovery]")
{
    TempFolder tmp;
    const juce::File original ("/songs/My song.mssong");
    auto song = model::Project::createDemo();
    song.bpm = 97.0;
    song.addTrack ("Unsaved idea");

    {
        app::SessionRecovery crashed (tmp.dir);
        REQUIRE (crashed.save (song, original).ok());
        // destroyed without discard(): what a crash or kill looks like to the next start
    }

    app::SessionRecovery next (tmp.dir);
    const auto found = next.orphans();
    REQUIRE (found.size() == 1);
    CHECK (found[0].original == original);
    CHECK (found[0].savedAt.toMilliseconds() > 0);

    model::Project restored;
    REQUIRE (app::SessionRecovery::restore (found[0], restored).ok());
    CHECK (restored.bpm == 97.0);
    CHECK (restored.tracks.back().name == "Unsaved idea");

    app::SessionRecovery::remove (found[0]);
    CHECK (next.orphans().empty());
    CHECK (tmp.dir.findChildFiles (juce::File::findFiles, false).isEmpty());
}

TEST_CASE ("Discarding on a clean exit leaves nothing behind", "[recovery]")
{
    TempFolder tmp;
    {
        app::SessionRecovery s (tmp.dir);
        REQUIRE (s.save (model::Project::createDemo(), {}).ok());
        s.discard();
        CHECK_FALSE (s.hasSavedCopy());
    }
    app::SessionRecovery next (tmp.dir);
    CHECK (next.orphans().empty());
    CHECK (tmp.dir.findChildFiles (juce::File::findFiles, false).isEmpty());
}

TEST_CASE ("Orphans are listed newest first and an unsaved song has no original", "[recovery]")
{
    TempFolder tmp;
    {
        app::SessionRecovery older (tmp.dir);
        REQUIRE (older.save (model::Project::createDemo(), juce::File ("/songs/old.mssong")).ok());
    }
    juce::Thread::sleep (20);
    {
        app::SessionRecovery newer (tmp.dir);
        REQUIRE (newer.save (model::Project::createDemo(), {}).ok());
    }
    app::SessionRecovery next (tmp.dir);
    const auto found = next.orphans();
    REQUIRE (found.size() == 2);
    CHECK (found[0].original == juce::File());
    CHECK (found[1].original == juce::File ("/songs/old.mssong"));
    CHECK (found[0].savedAt > found[1].savedAt);
    for (const auto& e : found)
        app::SessionRecovery::remove (e);
}
