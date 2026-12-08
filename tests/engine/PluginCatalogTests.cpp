#include <ms/engine/PluginCatalog.h>

#include <juce_events/juce_events.h>

#include <catch2/catch_test_macros.hpp>

using namespace ms;

namespace
{
    /** A unique temporary folder, removed afterwards (parallel tests never collide). */
    struct Folder
    {
        juce::File dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ms-plugins-" + juce::Uuid().toString());
        Folder() { dir.createDirectory(); }
        ~Folder() { dir.deleteRecursively(); }
    };

    juce::File copyOf (const char* source, const juce::File& into)
    {
        const juce::File from (juce::String::fromUTF8 (source));
        const auto to = into.getChildFile (from.getFileName());
        const bool copied = from.isDirectory() ? from.copyDirectoryTo (to) : from.copyFileTo (to);
        REQUIRE (copied);
        return to;
    }

    engine::PluginEntry entry (const juce::String& name, const juce::String& path, bool instrument, const juce::String& error = {})
    {
        engine::PluginEntry e;
        e.name = name;
        e.path = path;
        e.format = "VST3";
        e.isInstrument = instrument;
        e.error = error;
        return e;
    }

    juce::StringArray probeCommand (const juce::File& plugin, const char* extra = nullptr)
    {
        juce::StringArray c { juce::String::fromUTF8 (MS_PROBE_HELPER) };
        if (extra != nullptr) c.add (extra);
        c.add ("--probe-plugin");
        c.add (plugin.getFullPathName());
        return c;
    }
}

TEST_CASE ("Plugin files are found once, without bundle contents", "[plugins][catalog]")
{
    Folder folder;
    const auto clap = copyOf (MS_TEST_CLAP_PLUGIN, folder.dir);
    const auto vst3 = copyOf (MS_TEST_VST3_PLUGIN, folder.dir.getChildFile ("Vendor"));
    folder.dir.getChildFile ("notes.txt").replaceWithText ("not a plugin");

    // The same folder listed twice, and a nested folder of it, still give each file once.
    const auto files = engine::findPluginFiles ({ folder.dir, folder.dir, folder.dir.getChildFile ("Vendor") });
    REQUIRE (files.size() == 2);
    CHECK (std::find (files.begin(), files.end(), clap) != files.end());
    CHECK (std::find (files.begin(), files.end(), vst3) != files.end());
    CHECK (engine::pluginFormatOf (clap) == "CLAP");
    CHECK (engine::pluginFormatOf (vst3) == "VST3");
}

TEST_CASE ("Probing describes the test plugins and reports a broken file", "[plugins][catalog]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    for (const auto* path : { MS_TEST_CLAP_PLUGIN, MS_TEST_VST3_PLUGIN })
    {
        const auto e = engine::probePluginHere (juce::File (juce::String::fromUTF8 (path)));
        INFO (e.error);
        CHECK (e.usable());
        CHECK (e.isInstrument);
        CHECK (e.name.isNotEmpty());
        CHECK (e.modified > 0);
    }

    Folder folder;
    const auto broken = folder.dir.getChildFile ("Broken.clap");
    broken.replaceWithText ("this is not a shared library");
    const auto e = engine::probePluginHere (broken);
    CHECK_FALSE (e.usable());
    CHECK (e.name == "Broken");
}

TEST_CASE ("A child process probes plugins and survives crashes and hangs", "[plugins][catalog]")
{
    const juce::File clap (juce::String::fromUTF8 (MS_TEST_CLAP_PLUGIN));

    const auto ok = engine::probePluginInChild (probeCommand (clap), clap);
    INFO (ok.error);
    CHECK (ok.usable());
    CHECK (ok.isInstrument);
    CHECK (ok.path == clap.getFullPathName());

    const auto crashed = engine::probePluginInChild (probeCommand (clap, "--crash"), clap);
    CHECK_FALSE (crashed.usable());
    CHECK (crashed.error.contains ("crashed"));

    const auto hung = engine::probePluginInChild (probeCommand (clap, "--hang"), clap, 1500);
    CHECK_FALSE (hung.usable());
    CHECK (hung.error.contains ("did not answer"));

    const auto missing = engine::probePluginInChild ({ "/no/such/scanner-program" }, clap);
    CHECK_FALSE (missing.usable());
}

TEST_CASE ("The catalog caches entries, re-probes changed files and drops removed ones", "[plugins][catalog]")
{
    Folder folder;
    const auto clap = copyOf (MS_TEST_CLAP_PLUGIN, folder.dir);
    engine::PluginCatalog catalog;
    CHECK (catalog.needsProbe (clap));

    auto e = entry ("Test Synth", clap.getFullPathName(), true);
    engine::PluginCatalog::stampOf (clap, e.fileSize, e.modified);
    catalog.put (e);
    catalog.put (e);   // replacing, not adding
    REQUIRE (catalog.entries().size() == 1);
    CHECK_FALSE (catalog.needsProbe (clap));

    // A reinstall changes the date: probe again.
    clap.setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::hours (1));
    CHECK (catalog.needsProbe (clap));

    catalog.put (entry ("Warm Verb", folder.dir.getChildFile ("Warm Verb.vst3").getFullPathName(), false));
    catalog.put (entry ("Crashy", folder.dir.getChildFile ("Crashy.vst3").getFullPathName(), false, "it crashed"));

    // Cache file round trip, and a cache with duplicates loads each plugin once.
    const auto cache = folder.dir.getChildFile ("cache/plugin-cache.json");
    REQUIRE (catalog.save (cache).wasOk());
    engine::PluginCatalog loaded;
    REQUIRE (loaded.load (cache).wasOk());
    CHECK (loaded.entries().size() == 3);
    CHECK (loaded.find (clap.getFullPathName())->isInstrument);
    CHECK (loaded.find (folder.dir.getChildFile ("Crashy.vst3").getFullPathName())->error == "it crashed");

    auto doubled = juce::JSON::parse (cache);
    doubled["plugins"].getArray()->add (doubled["plugins"][0]);
    cache.replaceWithText (juce::JSON::toString (doubled));
    REQUIRE (loaded.load (cache).wasOk());
    CHECK (loaded.entries().size() == 3);

    cache.replaceWithText ("{\"version\": 99, \"plugins\": []}");
    CHECK (loaded.load (cache).failed());
    CHECK (loaded.entries().empty());

    // Plugins that are gone leave the catalog.
    CHECK (catalog.keepOnly ({ clap }) == 2);
    CHECK (catalog.entries().size() == 1);
}

TEST_CASE ("Catalog search and lookup by name", "[plugins][catalog]")
{
    engine::PluginCatalog c;
    c.put (entry ("Warm Verb", "/p/Warm Verb.vst3", false));
    c.put (entry ("Warm Pad", "/p/Warm Pad.vst3", true));
    c.put (entry ("Bass Station", "/p/Bass Station.clap", true));
    c.put (entry ("Crashy", "/p/Crashy.vst3", false, "it crashed"));

    CHECK (c.search ("warm").size() == 2);
    CHECK (c.search ("warm", true).size() == 1);
    CHECK (c.search ("instrument").size() == 2);
    CHECK (c.search ("crashy").empty());                   // failed ones are hidden...
    REQUIRE (c.search ("", std::nullopt, true).size() == 4);
    CHECK_FALSE (c.search ("", std::nullopt, true).back()->usable());   // ...or listed last

    CHECK (c.resolve ("bass station") != nullptr);
    CHECK (c.resolve ("Bass") != nullptr);                 // a unique prefix
    CHECK (c.resolve ("Warm") == nullptr);                 // two fit
    CHECK (c.resolve ("Warm", false)->name == "Warm Verb");
    CHECK (c.resolve ("/p/Warm Pad.vst3")->isInstrument);
    CHECK (c.resolve ("Crashy") == nullptr);
}
