#include <catch2/catch_test_macros.hpp>

#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginLoadMarker.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/engine/ProjectPlayer.h>

#include <juce_core/juce_core.h>

using namespace ms;
using namespace ms::engine;

namespace
{
    struct TempDir
    {
        juce::File dir;
        TempDir()
        {
            dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                      .getChildFile ("ms_plugin_mgr_" + juce::Uuid().toString().substring (0, 10));
            dir.createDirectory();
        }
        ~TempDir() { dir.deleteRecursively(); }
    };
}

TEST_CASE ("TP04: ProbeOutcome distinguishes crash, timeout, validation error, launch failure, and AAX detected-only", "[plugins][tp04]")
{
    TempDir tmp;
    const auto aax = tmp.dir.getChildFile ("ChannelStrip.aaxplugin");
    aax.createDirectory();
    const auto fakeVst3 = tmp.dir.getChildFile ("Broken.vst3");
    fakeVst3.replaceWithText ("not-a-plugin");

    // 1. AAX is detected-only and NEVER spawns the child process (even if given --crash).
    REQUIRE (pluginFormatOf (aax) == "AAX");
    REQUIRE (isDetectedOnlyPluginFormat (aax));
    const auto aaxEntry = probePluginInChild ({ MS_PROBE_HELPER, "--crash", "--probe-plugin", aax.getFullPathName() }, aax, 3000);
    CHECK (aaxEntry.format == "AAX");
    CHECK (aaxEntry.outcome == ProbeOutcome::unsupportedFormat);
    CHECK (aaxEntry.isUnsupportedFormat());
    CHECK_FALSE (aaxEntry.usable());
    CHECK_FALSE (aaxEntry.shouldAutoQuarantine());

    // 2. Crash -> ProbeOutcome::crash (auto-quarantine eligible).
    const auto crashEntry = probePluginInChild ({ MS_PROBE_HELPER, "--crash", "--probe-plugin", fakeVst3.getFullPathName() }, fakeVst3, 5000);
    CHECK (crashEntry.outcome == ProbeOutcome::crash);
    CHECK (crashEntry.shouldAutoQuarantine());

    // 3. Timeout -> ProbeOutcome::timeout (auto-quarantine eligible).
    const auto hangEntry = probePluginInChild ({ MS_PROBE_HELPER, "--hang", "--probe-plugin", fakeVst3.getFullPathName() }, fakeVst3, 400);
    CHECK (hangEntry.outcome == ProbeOutcome::timeout);
    CHECK (hangEntry.shouldAutoQuarantine());

    // 4. Clean child process reporting load error -> ProbeOutcome::validationError (NOT auto-quarantined).
    const auto invalidEntry = probePluginInChild ({ MS_PROBE_HELPER, "--probe-plugin", fakeVst3.getFullPathName() }, fakeVst3, 5000);
    CHECK (invalidEntry.outcome == ProbeOutcome::validationError);
    CHECK_FALSE (invalidEntry.usable());
    CHECK_FALSE (invalidEntry.shouldAutoQuarantine());

    // 5. Scanner launch failure -> ProbeOutcome::scannerLaunchFailed (NOT auto-quarantined).
    const auto badExe = tmp.dir.getChildFile ("definitely_missing_helper_binary_xyz");
    const auto launchEntry = probePluginInChild ({ badExe.getFullPathName(), "--probe-plugin", fakeVst3.getFullPathName() }, fakeVst3, 2000);
    CHECK (launchEntry.outcome == ProbeOutcome::scannerLaunchFailed);
    CHECK_FALSE (launchEntry.shouldAutoQuarantine());

    // 6. Real test CLAP plugin probes cleanly with stableId populated.
    const juce::File clapFile (MS_TEST_CLAP_PLUGIN);
    if (clapFile.exists())
    {
        const auto okEntry = probePluginInChild ({ MS_PROBE_HELPER, "--probe-plugin", clapFile.getFullPathName() }, clapFile, 10000);
        CHECK (okEntry.outcome == ProbeOutcome::ok);
        CHECK (okEntry.usable());
        CHECK (okEntry.format == "CLAP");
        CHECK (okEntry.stableId.startsWith ("clap:"));
        CHECK (okEntry.lastScannedUtc.isNotEmpty());
    }
}

TEST_CASE ("TP03: Discovery tracks offline roots and truncation without wiping catalog entries", "[plugins][tp03]")
{
    TempDir tmp;
    const auto rootA = tmp.dir.getChildFile ("RootA");
    const auto rootB = tmp.dir.getChildFile ("RootB");
    rootA.createDirectory();
    rootB.createDirectory();
    const auto f1 = rootA.getChildFile ("Alpha.vst3");
    const auto f2 = rootB.getChildFile ("Beta.clap");
    const auto f3 = rootA.getChildFile ("AvidOnly.aaxplugin");
    f1.replaceWithText ("a");
    f2.replaceWithText ("b");
    f3.createDirectory();

    const auto disc = discoverPluginFiles ({ rootA, rootB }, 100);
    CHECK_FALSE (disc.truncated);
    REQUIRE (disc.roots.size() == 2);
    CHECK (disc.roots[0].exists);
    CHECK (disc.roots[1].exists);
    CHECK (disc.files.size() == 3);

    // Truncation flag when maxFiles cap is hit.
    const auto trunc = discoverPluginFiles ({ rootA, rootB }, 1);
    CHECK (trunc.truncated);
    CHECK (trunc.files.size() == 1);

    PluginCatalog catalog;
    PluginEntry e1; e1.path = f1.getFullPathName(); e1.name = "Alpha"; e1.format = "VST3"; e1.presentOnDisk = true;
    PluginEntry e2; e2.path = f2.getFullPathName(); e2.name = "Beta";  e2.format = "CLAP"; e2.presentOnDisk = true;
    catalog.put (e1);
    catalog.put (e2);

    // Truncated scan must NOT mark anything missing.
    CHECK (catalog.reconcilePresence (trunc, false) == 0);
    CHECK (catalog.find (f2.getFullPathName())->presentOnDisk);

    // Partial folder-only scan of rootA must NOT mark rootB's entry missing.
    const auto rootADisc = discoverPluginFiles ({ rootA }, 100);
    CHECK (catalog.reconcilePresence (rootADisc, true) == 0);
    CHECK (catalog.find (f2.getFullPathName())->presentOnDisk);

    // Disconnecting rootB marks Beta as missing (presentOnDisk = false) while preserving its entry.
    rootB.deleteRecursively();
    const auto offlineDisc = discoverPluginFiles ({ rootA, rootB }, 100);
    CHECK (offlineDisc.roots[0].exists);
    CHECK_FALSE (offlineDisc.roots[1].exists);
    CHECK (catalog.reconcilePresence (offlineDisc, false) == 1);
    REQUIRE (catalog.find (f2.getFullPathName()) != nullptr);
    CHECK_FALSE (catalog.find (f2.getFullPathName())->presentOnDisk);
    CHECK_FALSE (catalog.find (f2.getFullPathName())->usable());
    CHECK (catalog.find (f1.getFullPathName())->presentOnDisk);
}

TEST_CASE ("TP05 & TP06: PluginPolicy independent flags, virtual collections, atomic persistence, and corrupt backup", "[plugins][tp05][tp06]")
{
    TempDir tmp;
    const auto policyFile = tmp.dir.getChildFile ("plugin-policy.json");
    const juce::String p1 = tmp.dir.getChildFile ("ProQ.clap").getFullPathName();
    const juce::String p2 = tmp.dir.getChildFile ("CrashBox.vst3").getFullPathName();

    PluginPolicy pol;
    CHECK (pol.setHidden (p1, true, "clap:proq"));
    CHECK (pol.isHidden (p1));
    CHECK_FALSE (pol.isDisabled (p1));
    CHECK_FALSE (pol.isQuarantined (p1));
    CHECK_FALSE (pol.isBlockedFromLoading (p1));   // Hidden still loads in existing songs!
    CHECK_FALSE (pol.isVisibleInPickers (p1));

    CHECK (pol.setDisabled (p1, true, "clap:proq"));
    CHECK (pol.isHidden (p1));
    CHECK (pol.isDisabled (p1));
    CHECK (pol.isBlockedFromLoading (p1));
    // Clearing disabled keeps hidden intact (strict independence).
    CHECK (pol.setDisabled (p1, false, "clap:proq"));
    CHECK (pol.isHidden (p1));
    CHECK_FALSE (pol.isDisabled (p1));

    CHECK (pol.quarantine (p2, QuarantineReason::probeCrash, "crashed in probe", "vst3:crash", 12345, 999));
    CHECK (pol.isQuarantined (p2));
    CHECK (pol.isBlockedFromLoading (p2));
    CHECK (pol.quarantinedCount() == 1);

    CHECK (pol.addCollection ("Mix Bus"));
    CHECK (pol.addCollection ("Vocal Chain"));
    CHECK (pol.setInCollection (p1, "Mix Bus", true, "clap:proq"));
    CHECK (pol.renameCollection ("Mix Bus", "Master Bus"));
    CHECK (pol.collectionsOf (p1).contains ("Master Bus"));

    REQUIRE (pol.save (policyFile).wasOk());

    PluginPolicy reloaded;
    REQUIRE (reloaded.load (policyFile).wasOk());
    CHECK (reloaded.isHidden (p1));
    CHECK_FALSE (reloaded.isDisabled (p1));
    CHECK (reloaded.isQuarantined (p2));
    CHECK (reloaded.entryFor (p2).quarantineReason == QuarantineReason::probeCrash);
    CHECK (reloaded.collectionsOf (p1).contains ("Master Bus"));

    // Stable ID fallback when a plugin file is moved to another folder.
    const juce::String movedP2 = tmp.dir.getChildFile ("Moved/CrashBox.vst3").getFullPathName();
    CHECK (reloaded.isQuarantined (movedP2, "vst3:crash"));

    // Corrupt JSON creates backup instead of crashing.
    policyFile.replaceWithText ("{ broken json");
    PluginPolicy broken;
    CHECK (broken.load (policyFile).failed());
    CHECK (policyFile.getSiblingFile ("plugin-policy.json.corrupt.bak").existsAsFile());
}

TEST_CASE ("TP07: PluginLoadMarker persists across simulated crash and clears on clean scope exit", "[plugins][tp07]")
{
    TempDir tmp;
    const auto markerFile = tmp.dir.getChildFile ("plugin-load-active.json");

    PendingPluginLoad info;
    info.path = tmp.dir.getChildFile ("BadSynth.vst3").getFullPathName();
    info.name = "BadSynth";
    info.stage = "restoreState";
    info.song = "Door Half-Open";

    {
        PluginLoadMarker::ScopedGuard guard (markerFile, info);
        const auto readBack = PluginLoadMarker::read (markerFile);
        REQUIRE (readBack.has_value());
        CHECK (readBack->name == "BadSynth");
        CHECK (readBack->stage == "restoreState");
        CHECK (readBack->quarantineReason() == QuarantineReason::hostCrashOnStateRestore);
    }
    // Normal scope exit removes the marker.
    CHECK_FALSE (PluginLoadMarker::read (markerFile).has_value());

    // Direct write (simulating abrupt process termination before clear) survives on disk.
    REQUIRE (PluginLoadMarker::write (markerFile, info));
    const auto afterCrash = PluginLoadMarker::read (markerFile);
    REQUIRE (afterCrash.has_value());
    CHECK (afterCrash->song == "Door Half-Open");
    PluginLoadMarker::clear (markerFile);
    CHECK_FALSE (markerFile.existsAsFile());
}

TEST_CASE ("TP05 & TP08: ProjectPlayer enforces disabled/quarantined/Safe Recovery while preserving pluginState and built-in Mr effects", "[plugins][tp05][tp08]")
{
    const juce::File clapFile (MS_TEST_CLAP_PLUGIN);
    if (! clapFile.exists())
        SKIP ("Test CLAP fixture not present");

    model::Project song;
    song.mixer.resize (2);
    song.mixer[0].name = "Master";
    song.mixer[1].name = "Synth Ch";

    const auto instId = song.addInstrument ("TestClap", model::InstrumentKind::plugin, clapFile.getFullPathName().toStdString());
    auto* inst = song.findInstrument (instId);
    REQUIRE (inst != nullptr);
    inst->mixerChannel = 1;
    inst->pluginState = model::SharedBlob ("U0FWRURfU1RBVEVfQllURVM=");   // opaque saved state blob

    // Add a built-in "Mr Tone EQ" effect to prove built-ins remain active in Safe Recovery Mode.
    const auto builtInId = song.addEffect (1, "mrToneEq");
    REQUIRE (builtInId != model::invalidId);

    // 1. Safe Song Recovery Mode skips the third-party instrument, preserves pluginState, and keeps Mr Tone EQ running.
    ProjectPlayer player;
    player.prepare (48000.0, 512);
    PluginPolicy pol;
    player.setPluginLoadPolicy (pol.makeLoadPolicy (true, "SafeTest"));
    player.setProject (song);

    CHECK (player.instrumentPlugin (instId) == nullptr);
    CHECK (player.builtInEffect (builtInId) != nullptr);
    CHECK_FALSE (player.skippedPlugins().empty());
    CHECK (player.capturePluginStates (song) == 0);
    CHECK (song.findInstrument (instId)->pluginState.str() == "U0FWRURfU1RBVEVfQllURVM=");

    // 2. Quarantined plugin is blocked even outside Safe Mode; disabling Safe Mode leaves it blocked.
    pol.quarantine (clapFile.getFullPathName(), QuarantineReason::hostCrashOnLoad, "crashed", {});
    player.setPluginLoadPolicy (pol.makeLoadPolicy (false, "QuarantineTest"));
    player.setProject (song);
    CHECK (player.instrumentPlugin (instId) == nullptr);
    CHECK (song.findInstrument (instId)->pluginState.str() == "U0FWRURfU1RBVEVfQllURVM=");

    // 3. Restoring from quarantine allows the plugin to load again cleanly.
    pol.clearQuarantine (clapFile.getFullPathName());
    player.setPluginLoadPolicy (pol.makeLoadPolicy (false, "RestoredTest"));
    player.setProject (song);
    CHECK (player.instrumentPlugin (instId) != nullptr);
    CHECK (player.skippedPlugins().empty());

    // 4. Mid-session disabling immediately drops the cached runtime without losing pluginState.
    pol.setDisabled (clapFile.getFullPathName(), true);
    player.setPluginLoadPolicy (pol.makeLoadPolicy (false, "DisabledTest"));
    player.setProject (song);
    CHECK (player.instrumentPlugin (instId) == nullptr);
    CHECK_FALSE (player.skippedPlugins().empty());
}
