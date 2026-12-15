#include <catch2/catch_test_macros.hpp>

#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginLoadMarker.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/engine/PluginRemoval.h>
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

// =============================================================================
// ADR-0149 Addendum: Third-party Plugin Removal & Cleanup (Acceptance Tests R1-R8)
// =============================================================================
namespace
{
    class MockPluginRemovalOsAdapter final : public PluginRemovalOsAdapter
    {
    public:
        juce::File fakeTrashDir;
        bool forceSymlink = false;
        bool forceProtected = false;
        bool forceSharedShell = false;
        bool trashAvailable = true;
        bool forceLocked = false;
        bool simulateAbortedSuccess = false;
        bool simulateTrashCancel = false;
        bool simulateTrashUnavailableAtRun = false;
        bool simulateUninstallCancel = false;
        bool simulateUninstallFail = false;
        UninstallInfo customUninstallInfo;
        mutable int moveToTrashCalls = 0;
        mutable int openUninstallCalls = 0;

        explicit MockPluginRemovalOsAdapter (juce::File trashFolder) : fakeTrashDir (std::move (trashFolder))
        {
            fakeTrashDir.createDirectory();
            customUninstallInfo.method = UninstallMethod::osInstalledApps;
            customUninstallInfo.displayName = "Windows Installed Apps";
            customUninstallInfo.launcherDescription = "Opens Windows Installed Apps.";
            customUninstallInfo.suiteWarning = "May affect other formats in the same suite.";
            customUninstallInfo.targetCommandOrId = "ms-settings:appsfeatures";
        }

        bool isSymlinkOrRedirected (const juce::File& file, const juce::File& root) const override
        {
            juce::ignoreUnused (file, root);
            return forceSymlink;
        }
        bool isProtectedSystemPath (const juce::File& file) const override
        {
            juce::ignoreUnused (file);
            return forceProtected;
        }
        bool isSharedShellOrMultiProductBundle (const juce::File& file, juce::String& reasonOut) const override
        {
            if (forceSharedShell || file.getFileNameWithoutExtension().toLowerCase().contains ("waveshell"))
            {
                reasonOut = "Shared multi-plugin shell container.";
                return true;
            }
            return false;
        }
        bool supportsRecoverableTrash (const juce::File&, juce::String& reasonOut) const override
        {
            if (! trashAvailable)
            {
                reasonOut = "Recoverable Recycle Bin is unavailable for this volume.";
                return false;
            }
            return true;
        }
        FileIdentity inspectFileIdentity (const juce::File& file) const override
        {
            return computePluginFileIdentity (file);
        }
        UninstallInfo detectUninstallInfo (const juce::File&, const PluginEntry*) const override
        {
            return customUninstallInfo;
        }
        TrashResult moveToTrash (const juce::File& file) const override
        {
            ++moveToTrashCalls;
            TrashResult r;
            if (simulateAbortedSuccess)
            {
                // Simulates an OS API returning S_OK while GetAnyOperationsAborted() is TRUE.
                r.outcome = TrashOutcome::movedToTrash;
                r.anyOperationsAborted = true;
                r.detail = "Simulated S_OK with GetAnyOperationsAborted=TRUE";
                return r;
            }
            if (simulateTrashCancel)
            {
                r.outcome = TrashOutcome::cancelled;
                r.detail = "User cancelled simulated Recycle Bin move.";
                return r;
            }
            if (simulateTrashUnavailableAtRun)
            {
                r.outcome = TrashOutcome::unavailable;
                r.detail = "Recycle Bin unavailable; refused permanent delete.";
                return r;
            }
            const auto dest = fakeTrashDir.getChildFile (file.getFileName());
            if (! file.moveFileTo (dest))
            {
                r.outcome = TrashOutcome::failed;
                r.detail = "Could not move fixture into fake trash dir.";
                return r;
            }
            r.outcome = TrashOutcome::movedToTrash;
            r.detail = "Moved fixture to fake Recycle Bin.";
            return r;
        }
        UninstallLaunchResult openUninstallWorkflow (const UninstallInfo&) const override
        {
            ++openUninstallCalls;
            UninstallLaunchResult r;
            if (simulateUninstallCancel)
            {
                r.cancelled = true;
                r.detail = "Simulated uninstall launch cancelled.";
                return r;
            }
            if (simulateUninstallFail)
            {
                r.opened = false;
                r.detail = "Simulated uninstall launch failure.";
                return r;
            }
            r.opened = true;
            r.detail = "Opened simulated external uninstaller.";
            return r;
        }
        bool isFileLocked (const juce::File&) const override { return forceLocked; }
        juce::String trashDisplayName() const override { return "Recycle Bin"; }
    };

    juce::File makeFakeVst3Bundle (const juce::File& root, const juce::String& name)
    {
        const auto bundle = root.getChildFile (name + ".vst3");
        const auto binDir = bundle.getChildFile ("Contents/x86_64-win");
        binDir.createDirectory();
        binDir.getChildFile (name + ".vst3").replaceWithText ("fake-vst3-binary-" + name);
        return bundle;
    }

    PluginEntry makeCatalogEntry (const juce::File& file, const juce::String& name, const juce::String& vendor,
                                  const juce::String& format, ProbeOutcome outcome = ProbeOutcome::ok,
                                  const juce::String& error = {})
    {
        PluginEntry e;
        e.path = file.getFullPathName();
        e.name = name;
        e.vendor = vendor;
        e.version = "1.2.3";
        e.format = format;
        e.stableId = format.toLowerCase() + ":" + name.toLowerCase();
        e.outcome = outcome;
        e.presentOnDisk = file.exists();
        e.error = error;
        if (file.exists())
            PluginCatalog::stampOf (file, e.fileSize, e.modified);
        return e;
    }
}

TEST_CASE ("R1: Removal eligibility covers Disabled, genuine Failed and Quarantined, and excludes Built-in, Ready, Hidden-only, AAX and scan-launch failures", "[plugins][removal][r1]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("VST3");
    root.createDirectory();
    MockPluginRemovalOsAdapter os (tmp.dir.getChildFile ("FakeTrash"));

    const auto fReady = makeFakeVst3Bundle (root, "ReadySynth");
    const auto fHidden = makeFakeVst3Bundle (root, "HiddenEq");
    const auto fDisabled = makeFakeVst3Bundle (root, "DisabledComp");
    const auto fHiddenDisabled = makeFakeVst3Bundle (root, "HiddenDisabled");
    const auto fFailedVal = makeFakeVst3Bundle (root, "BrokenPlugin");
    const auto fLaunchFail = makeFakeVst3Bundle (root, "LaunchFailPlugin");
    const auto fCancelled = makeFakeVst3Bundle (root, "CancelledPlugin");
    const auto fQuarantined = makeFakeVst3Bundle (root, "CrashDelay");
    const auto fAax = root.getChildFile ("ProToolsOnly.aaxplugin");
    fAax.createDirectory();

    PluginCatalog catalog;
    catalog.put (makeCatalogEntry (fReady, "ReadySynth", "Acme", "VST3", ProbeOutcome::ok));
    catalog.put (makeCatalogEntry (fHidden, "HiddenEq", "Acme", "VST3", ProbeOutcome::ok));
    catalog.put (makeCatalogEntry (fDisabled, "DisabledComp", "Acme", "VST3", ProbeOutcome::ok));
    catalog.put (makeCatalogEntry (fHiddenDisabled, "HiddenDisabled", "Acme", "VST3", ProbeOutcome::ok));
    catalog.put (makeCatalogEntry (fFailedVal, "BrokenPlugin", "Acme", "VST3", ProbeOutcome::validationError, "invalid factory"));
    catalog.put (makeCatalogEntry (fLaunchFail, "LaunchFailPlugin", "Acme", "VST3", ProbeOutcome::scannerLaunchFailed, "could not start child"));
    catalog.put (makeCatalogEntry (fCancelled, "CancelledPlugin", "Acme", "VST3", ProbeOutcome::cancelled, "cancelled"));
    catalog.put (makeCatalogEntry (fQuarantined, "CrashDelay", "Acme", "VST3", ProbeOutcome::crash, "segfault"));
    catalog.put (makeUnsupportedPluginEntry (fAax));

    PluginPolicy pol;
    pol.setHidden (fHidden.getFullPathName(), true);
    pol.setDisabled (fDisabled.getFullPathName(), true);
    pol.setHidden (fHiddenDisabled.getFullPathName(), true);
    pol.setDisabled (fHiddenDisabled.getFullPathName(), true);
    pol.quarantine (fQuarantined.getFullPathName(), QuarantineReason::probeCrash, "crashed in probe");

    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };
    const PluginRemovalBusyState idle;

    // Built-in Mr plugins are strictly out of scope.
    CHECK (isBuiltInPluginIdentifierOrPath ("mrToneEq"));
    CHECK (isBuiltInPluginIdentifierOrPath ("Mr Limiter"));
    CHECK (isBuiltInPluginIdentifierOrPath ("builtin:limiter"));
    {
        PluginPolicyEntry bi; bi.path = "mrToneEq";
        const auto e = evaluatePluginRemovalEligibility (nullptr, bi, roots, rootStatus, false, catalog, idle, os);
        CHECK_FALSE (e.eligibleForAnyRemoval);
    }

    // Ready & Hidden-only -> ineligible.
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (fReady.getFullPathName()), pol.entryFor (fReady.getFullPathName()), roots, rootStatus, false, catalog, idle, os).eligibleForAnyRemoval);
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (fHidden.getFullPathName()), pol.entryFor (fHidden.getFullPathName()), roots, rootStatus, false, catalog, idle, os).eligibleForAnyRemoval);

    // Detected-only AAX -> ineligible.
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (fAax.getFullPathName()), pol.entryFor (fAax.getFullPathName()), roots, rootStatus, false, catalog, idle, os).eligibleForAnyRemoval);

    // Scanner launch failure & cancelled scan -> ineligible (not evidence of a bad plugin).
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (fLaunchFail.getFullPathName()), pol.entryFor (fLaunchFail.getFullPathName()), roots, rootStatus, false, catalog, idle, os).eligibleForAnyRemoval);
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (fCancelled.getFullPathName()), pol.entryFor (fCancelled.getFullPathName()), roots, rootStatus, false, catalog, idle, os).eligibleForAnyRemoval);

    // Disabled, Hidden+Disabled, genuine validation failure, and Quarantined -> eligible for all 3 actions.
    for (const auto& f : { fDisabled, fHiddenDisabled, fFailedVal, fQuarantined })
    {
        const auto e = evaluatePluginRemovalEligibility (catalog.find (f.getFullPathName()), pol.entryFor (f.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
        INFO (f.getFileName().toStdString());
        CHECK (e.eligibleForAnyRemoval);
        CHECK (e.canUninstall);
        CHECK (e.canMoveToTrash);
        CHECK (e.canRemoveFromList);
    }
}

TEST_CASE ("R2: Cancellation and aborted OS operations never report success and leave files and policy intact", "[plugins][removal][r2]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("VST3");
    root.createDirectory();
    MockPluginRemovalOsAdapter os (tmp.dir.getChildFile ("FakeTrash"));

    const auto f = makeFakeVst3Bundle (root, "AbortTest");
    PluginCatalog catalog;
    catalog.put (makeCatalogEntry (f, "AbortTest", "Acme", "VST3", ProbeOutcome::crash, "crash"));
    PluginPolicy pol;
    pol.quarantine (f.getFullPathName(), QuarantineReason::probeCrash, "crash");

    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };
    const PluginRemovalBusyState idle;
    const auto elig = evaluatePluginRemovalEligibility (catalog.find (f.getFullPathName()), pol.entryFor (f.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    REQUIRE (elig.canMoveToTrash);

    // Simulated S_OK with GetAnyOperationsAborted=TRUE MUST return cancelled, NEVER succeeded!
    os.simulateAbortedSuccess = true;
    const auto resAbort = executePluginRemoval (PluginRemovalAction::moveToTrash, elig, roots, rootStatus, false, catalog, pol, idle, os, nullptr, nullptr);
    CHECK (resAbort.status == RemovalStatus::cancelled);
    CHECK_FALSE (resAbort.fileRemovedFromDisk);
    CHECK (f.exists());
    CHECK (catalog.find (f.getFullPathName()) != nullptr);
    CHECK (pol.isQuarantined (f.getFullPathName()));
    CHECK_FALSE (pol.isRemovedFromCatalog (f.getFullPathName()));

    // Simulated uninstall cancel leaves everything untouched.
    os.simulateAbortedSuccess = false;
    os.simulateUninstallCancel = true;
    const auto resUninst = executePluginRemoval (PluginRemovalAction::uninstall, elig, roots, rootStatus, false, catalog, pol, idle, os, nullptr, nullptr);
    CHECK (resUninst.status == RemovalStatus::cancelled);
    CHECK (f.exists());
    CHECK (catalog.find (f.getFullPathName()) != nullptr);
}

TEST_CASE ("R3: Recycling a standalone VST3 bundle leaves sibling CLAP, parent, presets, samples and unrelated catalog entries intact", "[plugins][removal][r3]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("Plugins");
    root.createDirectory();
    const auto fakeTrash = tmp.dir.getChildFile ("FakeTrash");
    MockPluginRemovalOsAdapter os (fakeTrash);

    const auto vst3 = makeFakeVst3Bundle (root, "OrbitDelay");
    const auto clap = root.getChildFile ("OrbitDelay.clap");
    clap.replaceWithText ("fake-clap-binary");
    const auto other = makeFakeVst3Bundle (root, "OtherVerb");
    const auto presetsDir = root.getChildFile ("Presets");
    presetsDir.createDirectory();
    const auto presetFile = presetsDir.getChildFile ("OrbitDelay.fxp");
    presetFile.replaceWithText ("preset-data");
    const auto samplesDir = root.getChildFile ("Samples");
    samplesDir.createDirectory();
    const auto sampleFile = samplesDir.getChildFile ("kick.wav");
    sampleFile.replaceWithText ("sample-data");

    PluginCatalog catalog;
    catalog.put (makeCatalogEntry (vst3, "Orbit Delay", "Orbit Audio", "VST3", ProbeOutcome::crash, "crashed"));
    catalog.put (makeCatalogEntry (clap, "Orbit Delay", "Orbit Audio", "CLAP", ProbeOutcome::ok));
    catalog.put (makeCatalogEntry (other, "Other Verb", "Other Audio", "VST3", ProbeOutcome::ok));

    PluginPolicy pol;
    pol.quarantine (vst3.getFullPathName(), QuarantineReason::probeCrash, "crashed in probe", "vst3:orbit delay");
    pol.setInCollection (vst3.getFullPathName(), "Delays", true, "vst3:orbit delay");

    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };
    const PluginRemovalBusyState idle;
    const auto elig = evaluatePluginRemovalEligibility (catalog.find (vst3.getFullPathName()), pol.entryFor (vst3.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    REQUIRE (elig.canMoveToTrash);
    CHECK (elig.siblingFormatPaths.size() == 1);

    const auto cacheFile = tmp.dir.getChildFile ("plugin-cache.json");
    const auto polFile = tmp.dir.getChildFile ("plugin-policy.json");
    const auto res = executePluginRemoval (PluginRemovalAction::moveToTrash, elig, roots, rootStatus, false, catalog, pol, idle, os,
                                           [&] { return catalog.save (cacheFile); },
                                           [&] { return pol.save (polFile); });

    CHECK (res.status == RemovalStatus::succeeded);
    CHECK (res.fileRemovedFromDisk);
    CHECK (res.catalogUpdated);
    CHECK_FALSE (vst3.exists());
    CHECK (fakeTrash.getChildFile ("OrbitDelay.vst3").exists());
    // Siblings, parent, presets, samples, unrelated entries all survive!
    CHECK (clap.existsAsFile());
    CHECK (other.exists());
    CHECK (root.isDirectory());
    CHECK (presetFile.existsAsFile());
    CHECK (sampleFile.existsAsFile());
    CHECK (catalog.find (vst3.getFullPathName()) == nullptr);
    CHECK (catalog.find (clap.getFullPathName()) != nullptr);
    CHECK (catalog.find (other.getFullPathName()) != nullptr);
    // Durable quarantine & collection policy preserved; active count excludes removed item.
    CHECK (pol.isQuarantined (vst3.getFullPathName()));
    CHECK (pol.isRemovedFromCatalog (vst3.getFullPathName()));
    CHECK (pol.quarantinedCount() == 0);
    CHECK (pol.collectionsOf (vst3.getFullPathName()).contains ("Delays"));
    REQUIRE (! pol.removalHistory().empty());
    CHECK (pol.removalHistory().front().action == "trash");
    CHECK (pol.removalHistory().front().result == "succeeded");

    // Persistence failure after file move reports both facts and never retries moveToTrash!
    const auto vst3b = makeFakeVst3Bundle (root, "SaveFailPlugin");
    catalog.put (makeCatalogEntry (vst3b, "SaveFailPlugin", "Acme", "VST3", ProbeOutcome::ok));
    pol.setDisabled (vst3b.getFullPathName(), true);
    const auto eligB = evaluatePluginRemovalEligibility (catalog.find (vst3b.getFullPathName()), pol.entryFor (vst3b.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    const int callsBefore = os.moveToTrashCalls;
    const auto resFailSave = executePluginRemoval (PluginRemovalAction::moveToTrash, eligB, roots, rootStatus, false, catalog, pol, idle, os,
                                                   [] { return juce::Result::fail ("disk full"); },
                                                   [&] { return pol.save (polFile); });
    CHECK (resFailSave.status == RemovalStatus::catalogSaveFailedAfterMove);
    CHECK (resFailSave.fileRemovedFromDisk);
    CHECK (resFailSave.catalogPersistenceFailed);
    CHECK (os.moveToTrashCalls == callsBefore + 1);
}

TEST_CASE ("R4: Unsafe targets (roots, symlinks, shared shells, nested bundles, installer suites, protected paths, swapped targets, unavailable Trash) are rejected", "[plugins][removal][r4]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("VST3");
    root.createDirectory();
    MockPluginRemovalOsAdapter os (tmp.dir.getChildFile ("FakeTrash"));

    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };
    const PluginRemovalBusyState idle;
    PluginCatalog catalog;
    PluginPolicy pol;

    // 1. Scan root itself -> rejected.
    {
        PluginEntry rootEntry = makeCatalogEntry (root, "VST3", "System", "VST3", ProbeOutcome::ok);
        catalog.put (rootEntry);
        pol.setDisabled (root.getFullPathName(), true);
        const auto e = evaluatePluginRemovalEligibility (catalog.find (root.getFullPathName()), pol.entryFor (root.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
        CHECK_FALSE (e.canMoveToTrash);
    }

    // 2. Shared shell (WaveShell) -> rejected.
    {
        const auto shell = makeFakeVst3Bundle (root, "WaveShell1-VST3");
        catalog.put (makeCatalogEntry (shell, "WaveShell1", "Waves", "VST3", ProbeOutcome::ok));
        pol.setDisabled (shell.getFullPathName(), true);
        const auto e = evaluatePluginRemovalEligibility (catalog.find (shell.getFullPathName()), pol.entryFor (shell.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
        CHECK_FALSE (e.canMoveToTrash);
    }

    // 3. Multi-product bundle (nested .vst3 inside a .vst3 bundle) -> rejected.
    {
        const auto multi = makeFakeVst3Bundle (root, "SuiteContainer");
        makeFakeVst3Bundle (multi.getChildFile ("Contents"), "SubPlugin");
        catalog.put (makeCatalogEntry (multi, "SuiteContainer", "SuiteCo", "VST3", ProbeOutcome::ok));
        pol.setDisabled (multi.getFullPathName(), true);
        const auto e = evaluatePluginRemovalEligibility (catalog.find (multi.getFullPathName()), pol.entryFor (multi.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
        CHECK_FALSE (e.canMoveToTrash);
    }

    // 4. Symlink / redirected path, Protected location, Installer-managed suite, Unavailable Trash -> all rejected.
    const auto normal = makeFakeVst3Bundle (root, "NormalFx");
    catalog.put (makeCatalogEntry (normal, "NormalFx", "Acme", "VST3", ProbeOutcome::ok));
    pol.setDisabled (normal.getFullPathName(), true);

    os.forceSymlink = true;
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (normal.getFullPathName()), pol.entryFor (normal.getFullPathName()), roots, rootStatus, false, catalog, idle, os).canMoveToTrash);
    os.forceSymlink = false;

    os.forceProtected = true;
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (normal.getFullPathName()), pol.entryFor (normal.getFullPathName()), roots, rootStatus, false, catalog, idle, os).canMoveToTrash);
    os.forceProtected = false;

    os.customUninstallInfo.installerManaged = true;
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (normal.getFullPathName()), pol.entryFor (normal.getFullPathName()), roots, rootStatus, false, catalog, idle, os).canMoveToTrash);
    os.customUninstallInfo.installerManaged = false;

    os.trashAvailable = false;
    CHECK_FALSE (evaluatePluginRemovalEligibility (catalog.find (normal.getFullPathName()), pol.entryFor (normal.getFullPathName()), roots, rootStatus, false, catalog, idle, os).canMoveToTrash);
    os.trashAvailable = true;

    // 5. Swapped / modified target between eligibility evaluation and execution -> abortedTargetChanged!
    const auto pre = evaluatePluginRemovalEligibility (catalog.find (normal.getFullPathName()), pol.entryFor (normal.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    REQUIRE (pre.canMoveToTrash);
    // Real nested payload swap inside the bundle is caught automatically without manual tampering!
    normal.getChildFile ("Contents/x86_64-win/NormalFx.vst3").replaceWithText ("replaced-with-different-length-payload-1234567890");
    const auto resSwap = executePluginRemoval (PluginRemovalAction::moveToTrash, pre, roots, rootStatus, false, catalog, pol, idle, os, nullptr, nullptr);
    CHECK (resSwap.status == RemovalStatus::abortedTargetChanged);
    CHECK (normal.exists());

    // 6. Unavailable Trash reported at execution time -> trashUnavailable, NEVER permanently deleted!
    os.simulateTrashUnavailableAtRun = true;
    const auto pre2 = evaluatePluginRemovalEligibility (catalog.find (normal.getFullPathName()), pol.entryFor (normal.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    const auto resUnavail = executePluginRemoval (PluginRemovalAction::moveToTrash, pre2, roots, rootStatus, false, catalog, pol, idle, os, nullptr, nullptr);
    CHECK (resUnavail.status == RemovalStatus::trashUnavailable);
    CHECK (normal.exists());
}

TEST_CASE ("R5: Running instances, scans, retests, exports and open editors block removal; saved disabled slots do not falsely block", "[plugins][removal][r5]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("VST3");
    root.createDirectory();
    MockPluginRemovalOsAdapter os (tmp.dir.getChildFile ("FakeTrash"));

    const auto f = makeFakeVst3Bundle (root, "BusySynth");
    PluginCatalog catalog;
    catalog.put (makeCatalogEntry (f, "BusySynth", "Acme", "VST3", ProbeOutcome::ok));
    PluginPolicy pol;
    pol.setDisabled (f.getFullPathName(), true);

    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };

    // Each active runtime conflict blocks Trash & Uninstall.
    auto checkConflictBlocks = [&] (PluginRemovalBusyState b)
    {
        const auto e = evaluatePluginRemovalEligibility (catalog.find (f.getFullPathName()), pol.entryFor (f.getFullPathName()), roots, rootStatus, false, catalog, b, os);
        CHECK (e.inUseBlocked);
        CHECK_FALSE (e.canMoveToTrash);
        CHECK_FALSE (e.canUninstall);
    };

    { PluginRemovalBusyState b; b.scanning = true;      checkConflictBlocks (b); }
    { PluginRemovalBusyState b; b.retesting = true;     checkConflictBlocks (b); }
    { PluginRemovalBusyState b; b.exporting = true;     checkConflictBlocks (b); }
    { PluginRemovalBusyState b; b.freezing = true;      checkConflictBlocks (b); }
    { PluginRemovalBusyState b; b.playing = true;       checkConflictBlocks (b); }
    { PluginRemovalBusyState b; b.recording = true;     checkConflictBlocks (b); }
    { PluginRemovalBusyState b; b.hasOpenEditor = true; checkConflictBlocks (b); }
    {
        PluginRemovalBusyState b;
        b.songSlots.push_back ({ "Rack (BusySynth)", true, false });
        checkConflictBlocks (b);
    }

    // Disabled slot with saved state (NOT actively loaded) is listed in confirmation and does NOT block removal.
    PluginRemovalBusyState savedOnly;
    savedOnly.songSlots.push_back ({ "Channel 2, Slot 1", false, false });
    const auto eClean = evaluatePluginRemovalEligibility (catalog.find (f.getFullPathName()), pol.entryFor (f.getFullPathName()), roots, rootStatus, false, catalog, savedOnly, os);
    CHECK_FALSE (eClean.inUseBlocked);
    CHECK (eClean.canMoveToTrash);
    const auto confirm = formatRemovalConfirmationText (PluginRemovalAction::moveToTrash, eClean, "Recycle Bin");
    CHECK (confirm.contains ("Channel 2, Slot 1"));
    CHECK (confirm.contains ("saved/blocked"));
    CHECK (confirm.contains ("BusySynth"));
    CHECK (confirm.contains ("Acme"));
}

TEST_CASE ("R6: Uninstall launches vendor suite manager, distinguishes opened vs pending vs absent vs unavailable, and reconciles cleanly", "[plugins][removal][r6]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("VST3");
    root.createDirectory();
    MockPluginRemovalOsAdapter os (tmp.dir.getChildFile ("FakeTrash"));
    os.customUninstallInfo.method = UninstallMethod::vendorManager;
    os.customUninstallInfo.displayName = "Suite Manager";
    os.customUninstallInfo.installerManaged = true;
    os.customUninstallInfo.affectsMultipleProducts = true;
    os.customUninstallInfo.suiteWarning = "Uninstalling may remove both VST3 and CLAP formats in Acme Suite.";

    const auto f = makeFakeVst3Bundle (root, "SuiteSynth");
    PluginCatalog catalog;
    catalog.put (makeCatalogEntry (f, "SuiteSynth", "SuiteCo", "VST3", ProbeOutcome::ok));
    PluginPolicy pol;
    pol.setDisabled (f.getFullPathName(), true);

    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };
    const PluginRemovalBusyState idle;

    const auto elig = evaluatePluginRemovalEligibility (catalog.find (f.getFullPathName()), pol.entryFor (f.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    CHECK (elig.canUninstall);
    CHECK_FALSE (elig.canMoveToTrash);   // installer-managed suite uses Uninstall, not direct Trash!
    CHECK (formatRemovalConfirmationText (PluginRemovalAction::uninstall, elig, "Recycle Bin").contains ("Acme Suite"));

    // 1. Opening vendor manager returns uninstallOpened (NOT succeeded/uninstalled).
    const auto resOpen = executePluginRemoval (PluginRemovalAction::uninstall, elig, roots, rootStatus, false, catalog, pol, idle, os, nullptr, nullptr);
    CHECK (resOpen.status == RemovalStatus::uninstallOpened);
    CHECK (os.openUninstallCalls == 1);
    CHECK (catalog.find (f.getFullPathName()) != nullptr);

    // 2. Reconcile while still present -> stillInstalled.
    const auto recStill = reconcileAfterUninstall ({ f.getFullPathName() }, roots, catalog, pol, os, nullptr, nullptr);
    REQUIRE (recStill.items.size() == 1);
    CHECK (recStill.items[0].state == ReconcileState::stillInstalled);
    CHECK_FALSE (recStill.catalogChanged);

    // 3. Reconcile while locked -> removalPending.
    os.forceLocked = true;
    const auto recPending = reconcileAfterUninstall ({ f.getFullPathName() }, roots, catalog, pol, os, nullptr, nullptr);
    REQUIRE (recPending.items.size() == 1);
    CHECK (recPending.items[0].state == ReconcileState::removalPending);
    os.forceLocked = false;

    // 4. Simulate external uninstaller removing the bundle, then reconcile -> confirmedAbsent.
    REQUIRE (f.deleteRecursively());
    const auto recAbsent = reconcileAfterUninstall ({ f.getFullPathName() }, roots, catalog, pol, os, nullptr, nullptr);
    REQUIRE (recAbsent.items.size() == 1);
    CHECK (recAbsent.items[0].state == ReconcileState::confirmedAbsent);
    CHECK (recAbsent.catalogChanged);
    CHECK (catalog.find (f.getFullPathName()) == nullptr);
    CHECK (pol.isDisabled (f.getFullPathName()));
    CHECK (pol.isRemovedFromCatalog (f.getFullPathName()));

    // 5. Reconcile when root is offline -> unavailable (never falsely confirmedAbsent).
    const auto offlineRoot = tmp.dir.getChildFile ("OfflineDrive");
    const auto offlineFile = offlineRoot.getChildFile ("RemoteFx.vst3");
    catalog.put (makeCatalogEntry (offlineFile, "RemoteFx", "Acme", "VST3", ProbeOutcome::ok));
    const auto recUnavail = reconcileAfterUninstall ({ offlineFile.getFullPathName() }, { offlineRoot }, catalog, pol, os, nullptr, nullptr);
    REQUIRE (recUnavail.items.size() == 1);
    CHECK (recUnavail.items[0].state == ReconcileState::unavailable);
    CHECK (catalog.find (offlineFile.getFullPathName()) != nullptr);
}

TEST_CASE ("R7: Project recovery preserves plugin state, automation, routing and slot order; restoring file keeps quarantine block until cleared", "[plugins][removal][r7]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("Plugins");
    root.createDirectory();
    const auto fakeTrash = tmp.dir.getChildFile ("FakeTrash");
    MockPluginRemovalOsAdapter os (fakeTrash);

    const auto fxFile = makeFakeVst3Bundle (root, "OrbitDelay");
    PluginCatalog catalog;
    catalog.put (makeCatalogEntry (fxFile, "Orbit Delay", "Orbit Audio", "VST3", ProbeOutcome::crash, "host crash"));
    PluginPolicy pol;
    pol.quarantine (fxFile.getFullPathName(), QuarantineReason::hostCrashOnLoad, "crashed on load", "vst3:orbit delay");

    model::Project song;
    song.mixer.resize (3);
    song.mixer[0].name = "Master";
    song.mixer[1].name = "Vox";
    song.mixer[1].output = 2;
    song.mixer[2].name = "Vox Bus";

    const auto builtInId = song.addEffect (1, "mrToneEq");
    const auto plugId = song.addEffect (1, "plugin", fxFile.getFullPathName().toStdString());
    auto* plugFx = song.findEffect (plugId);
    REQUIRE (plugFx != nullptr);
    plugFx->pluginState = model::SharedBlob ("T1JCSVRfU1RBVEVfQllURVM=");
    plugFx->bypassed = false;
    const auto laneId = song.addAutomationLane (model::AutomationTarget::effectParam, 1, plugId, "plugin:0");
    song.findLane (laneId)->setPoint ({ 0.0, 0.25f });
    song.findLane (laneId)->setPoint ({ 4.0, 0.75f });

    // Recycle the quarantined plugin via fake OS adapter.
    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };
    const PluginRemovalBusyState idle;
    const auto elig = evaluatePluginRemovalEligibility (catalog.find (fxFile.getFullPathName()), pol.entryFor (fxFile.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    const auto res = executePluginRemoval (PluginRemovalAction::moveToTrash, elig, roots, rootStatus, false, catalog, pol, idle, os, nullptr, nullptr);
    REQUIRE (res.status == RemovalStatus::succeeded);

    // Load project into ProjectPlayer: slot order, pluginState, automation, routing and built-in Mr Tone EQ stay intact!
    ProjectPlayer player;
    player.prepare (48000.0, 512);
    player.setPluginLoadPolicy (pol.makeLoadPolicy (false, "RecoverySong"));
    player.setProject (song);
    CHECK (player.effectPlugin (plugId) == nullptr);
    CHECK (player.builtInEffect (builtInId) != nullptr);
    REQUIRE (song.mixer[1].effects.size() == 2);
    CHECK (song.mixer[1].effects[0].id == builtInId);
    CHECK (song.mixer[1].effects[1].id == plugId);
    CHECK (song.mixer[1].effects[1].pluginState.str() == "T1JCSVRfU1RBVEVfQllURVM=");
    CHECK (song.mixer[1].output == 2);
    CHECK (song.findLane (laneId) != nullptr);

    // Restore the file from fake trash and simulate rescan rediscovery -> quarantine block MUST STILL remain active!
    REQUIRE (fakeTrash.getChildFile ("OrbitDelay.vst3").moveFileTo (fxFile));
    const auto rediscovered = discoverPluginFiles (roots);
    REQUIRE (rediscovered.files.size() == 1);
    catalog.put (makeCatalogEntry (fxFile, "Orbit Delay", "Orbit Audio", "VST3", ProbeOutcome::ok));
    pol.setRemovedFromCatalog (fxFile.getFullPathName(), false, "vst3:orbit delay");
    CHECK (pol.isQuarantined (fxFile.getFullPathName()));
    CHECK (pol.isBlockedFromLoading (fxFile.getFullPathName()));
    CHECK (pol.quarantinedCount() == 1);
}

TEST_CASE ("R8: Catalog-only removal keeps disk files untouched, preserves durable policy, and never prunes offline roots", "[plugins][removal][r8]")
{
    TempDir tmp;
    const auto root = tmp.dir.getChildFile ("VST3");
    root.createDirectory();
    MockPluginRemovalOsAdapter os (tmp.dir.getChildFile ("FakeTrash"));

    const auto f = makeFakeVst3Bundle (root, "StaleBlocked");
    const auto binFile = f.getChildFile ("Contents/x86_64-win/StaleBlocked.vst3");
    const auto originalBytes = binFile.loadFileAsString();

    PluginCatalog catalog;
    catalog.put (makeCatalogEntry (f, "StaleBlocked", "Acme", "VST3", ProbeOutcome::crash, "crashed"));
    PluginPolicy pol;
    pol.quarantine (f.getFullPathName(), QuarantineReason::probeCrash, "crashed in probe", "vst3:stale");
    pol.setInCollection (f.getFullPathName(), "FX", true, "vst3:stale");

    const juce::Array<juce::File> roots { root };
    const std::vector<ScanRootStatus> rootStatus { { root, true, true } };
    const PluginRemovalBusyState idle;

    // 1. Catalog-only removal: zero file modifications, durable quarantine & collection kept, no active card left.
    const auto elig = evaluatePluginRemovalEligibility (catalog.find (f.getFullPathName()), pol.entryFor (f.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    REQUIRE (elig.canRemoveFromList);
    const auto res = executePluginRemoval (PluginRemovalAction::removeFromList, elig, roots, rootStatus, false, catalog, pol, idle, os, nullptr, nullptr);
    CHECK (res.status == RemovalStatus::succeeded);
    CHECK_FALSE (res.fileRemovedFromDisk);
    CHECK (os.moveToTrashCalls == 0);
    CHECK (binFile.loadFileAsString() == originalBytes);
    CHECK (catalog.find (f.getFullPathName()) == nullptr);
    CHECK (pol.isQuarantined (f.getFullPathName()));
    CHECK (pol.isRemovedFromCatalog (f.getFullPathName()));
    CHECK (pol.quarantinedCount() == 0);
    CHECK (pol.collectionsOf (f.getFullPathName()).contains ("FX"));

    // 2. Confirmed missing file under a connected, non-truncated root -> allows Remove from list ONLY (never Trash/Uninstall).
    const auto ghost = root.getChildFile ("GonePlugin.vst3");
    auto ghostEntry = makeCatalogEntry (ghost, "GonePlugin", "Acme", "VST3", ProbeOutcome::ok);
    ghostEntry.presentOnDisk = false;
    catalog.put (ghostEntry);
    const auto eligGhost = evaluatePluginRemovalEligibility (catalog.find (ghost.getFullPathName()), pol.entryFor (ghost.getFullPathName()), roots, rootStatus, false, catalog, idle, os);
    CHECK (eligGhost.missingConfirmedOnDisk);
    CHECK (eligGhost.canRemoveFromList);
    CHECK_FALSE (eligGhost.canMoveToTrash);
    CHECK_FALSE (eligGhost.canUninstall);

    // 3. Missing file under an OFFLINE root -> rootOfflineOrUncertain, ineligible (never auto-pruned!).
    const auto offlineRoot = tmp.dir.getChildFile ("OfflineDrive");
    const auto offlinePlugin = offlineRoot.getChildFile ("External.vst3");
    auto offEntry = makeCatalogEntry (offlinePlugin, "External", "Acme", "VST3", ProbeOutcome::ok);
    offEntry.presentOnDisk = false;
    catalog.put (offEntry);
    const std::vector<ScanRootStatus> offlineStatus { { offlineRoot, false, false } };
    const auto eligOff = evaluatePluginRemovalEligibility (catalog.find (offlinePlugin.getFullPathName()), pol.entryFor (offlinePlugin.getFullPathName()), { offlineRoot }, offlineStatus, false, catalog, idle, os);
    CHECK (eligOff.rootOfflineOrUncertain);
    CHECK_FALSE (eligOff.eligibleForAnyRemoval);
    CHECK_FALSE (eligOff.canRemoveFromList);
}
