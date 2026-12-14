#pragma once

#include <ms/engine/PluginCatalog.h>
#include <ms/engine/PluginPolicy.h>

#include <juce_core/juce_core.h>

#include <functional>
#include <vector>

namespace ms::engine
{
    /** Explicit, user-confirmed removal operations for eligible third-party plugins (ADR-0149 Addendum). */
    enum class PluginRemovalAction
    {
        uninstall,       ///< Open verified vendor manager or OS Installed Apps / uninstall interface
        moveToTrash,     ///< Move one verified standalone plugin file or bundle to OS Recycle Bin / Trash
        removeFromList   ///< Forget one catalog record only; files on disk and durable safety policy stay intact
    };

    enum class UninstallMethod
    {
        none,
        vendorManager,
        osPackage,
        osInstalledApps
    };

    enum class ReconcileState
    {
        stillInstalled,
        removalPending,
        unavailable,
        confirmedAbsent
    };

    enum class TrashOutcome
    {
        movedToTrash,
        cancelled,
        aborted,
        unavailable,
        locked,
        failed
    };

    enum class RemovalStatus
    {
        succeeded,
        uninstallOpened,
        cancelled,
        blockedInUse,
        blockedUnsafeTarget,
        blockedNotEligible,
        abortedTargetChanged,
        trashUnavailable,
        catalogSaveFailedAfterMove,
        failed
    };

    struct FileIdentity
    {
        juce::String canonicalPath;
        juce::int64 size = 0;
        juce::int64 modifiedMs = 0;
        int entryCount = 0;
        bool isDirectory = false;
        bool exists = false;

        [[nodiscard]] bool matches (const FileIdentity& other) const noexcept
        {
            return exists && other.exists
                   && isDirectory == other.isDirectory
                   && entryCount == other.entryCount
                   && size == other.size
                   && modifiedMs == other.modifiedMs
                   && normalizePluginPathKey (canonicalPath) == normalizePluginPathKey (other.canonicalPath);
        }
    };

    /** Computes a deterministic filesystem identity + content stamp for a standalone plugin file or bundle.
        For bundles, aggregates authoritative file sizes, file count, and MFT modification times across
        contained regular files (immune to Windows NTFS lazy directory-index timestamp updates). */
    [[nodiscard]] FileIdentity computePluginFileIdentity (const juce::File& file);

    struct UninstallInfo
    {
        UninstallMethod method = UninstallMethod::none;
        juce::String displayName;           ///< e.g. "Arturia Software Center" or "Windows Installed Apps"
        juce::String launcherDescription;   ///< user-facing explanation of what will open
        juce::String suiteWarning;          ///< non-empty when uninstalling may affect multiple formats/products
        bool installerManaged = false;      ///< true when verified as managed by a package/installer (disallows direct Trash)
        bool affectsMultipleProducts = false;
        juce::StringArray affectedProducts;
        juce::String targetCommandOrId;     ///< trusted executable path or OS settings URI (never from plugin/cache/project)
    };

    struct TrashResult
    {
        TrashOutcome outcome = TrashOutcome::failed;
        bool anyOperationsAborted = false;
        int platformCode = 0;
        juce::String detail;
    };

    struct UninstallLaunchResult
    {
        bool opened = false;
        bool cancelled = false;
        juce::String detail;
    };

    /** One reference to a third-party plugin in the currently open song. */
    struct SongSlotRef
    {
        juce::String location;     ///< e.g. "Rack (Lead Synth)" or "Mixer Channel 2, Slot 1"
        bool activelyLoaded = false; ///< true ONLY when a live runtime instance is currently loaded in ProjectPlayer
        bool bypassed = false;
    };

    /** Snapshot of host runtime state that blocks unsafe plugin file removal. */
    struct PluginRemovalBusyState
    {
        bool scanning = false;
        bool retesting = false;
        bool playing = false;
        bool recording = false;
        bool exporting = false;
        bool freezing = false;
        bool hasOpenEditor = false;
        std::vector<SongSlotRef> songSlots;

        [[nodiscard]] bool hasLoadedInstance() const noexcept
        {
            for (const auto& s : songSlots)
                if (s.activelyLoaded)
                    return true;
            return false;
        }
    };

    /** Full eligibility & safety inspection for one candidate third-party plugin installation. */
    struct PluginRemovalEligibility
    {
        juce::String path;
        juce::String stableId;
        juce::String name;
        juce::String vendor;
        juce::String version;
        juce::String format;
        juce::String statusKey;
        juce::String statusLabel;
        juce::String failureOrQuarantineReason;

        bool presentInCatalog = false;
        bool eligibleForAnyRemoval = false;
        bool canUninstall = false;
        bool canMoveToTrash = false;
        bool canRemoveFromList = false;

        juce::String ineligibleReason;
        juce::String uninstallBlockedReason;
        juce::String trashBlockedReason;
        juce::String catalogRemoveBlockedReason;

        bool missingConfirmedOnDisk = false;
        bool rootOfflineOrUncertain = false;
        bool inUseBlocked = false;
        juce::String inUseReason;

        std::vector<SongSlotRef> songSlots;
        juce::StringArray siblingFormatPaths;  ///< separate formats of the same product (left untouched by single-variant Trash)
        UninstallInfo uninstallInfo;
        FileIdentity capturedIdentity;
    };

    struct PluginRemovalResult
    {
        RemovalStatus status = RemovalStatus::failed;
        PluginRemovalAction action = PluginRemovalAction::removeFromList;
        juce::String summary;
        juce::String detail;
        bool fileRemovedFromDisk = false;
        bool catalogUpdated = false;
        bool catalogPersistenceFailed = false;
        bool policyPreserved = true;
        UninstallInfo uninstallInfo;
    };

    struct UninstallReconcileEntry
    {
        juce::String path;
        juce::String name;
        juce::String format;
        ReconcileState state = ReconcileState::stillInstalled;
        juce::String detail;
    };

    struct UninstallReconcileReport
    {
        std::vector<UninstallReconcileEntry> items;
        juce::String summary;
        bool catalogChanged = false;
    };

    /** Injectable OS adapter so all removal logic (R1-R8) is tested against disposable fixtures
        and mocked OS operations without ever touching real installed user plugins. */
    class PluginRemovalOsAdapter
    {
    public:
        virtual ~PluginRemovalOsAdapter() = default;

        [[nodiscard]] virtual bool isSymlinkOrRedirected (const juce::File& file, const juce::File& allowedRoot) const = 0;
        [[nodiscard]] virtual bool isProtectedSystemPath (const juce::File& file) const = 0;
        [[nodiscard]] virtual bool isSharedShellOrMultiProductBundle (const juce::File& file, juce::String& reasonOut) const = 0;
        [[nodiscard]] virtual bool supportsRecoverableTrash (const juce::File& file, juce::String& reasonOut) const = 0;
        [[nodiscard]] virtual FileIdentity inspectFileIdentity (const juce::File& file) const = 0;
        [[nodiscard]] virtual UninstallInfo detectUninstallInfo (const juce::File& file, const PluginEntry* entry) const = 0;
        [[nodiscard]] virtual TrashResult moveToTrash (const juce::File& file) const = 0;
        [[nodiscard]] virtual UninstallLaunchResult openUninstallWorkflow (const UninstallInfo& info) const = 0;
        [[nodiscard]] virtual bool isFileLocked (const juce::File& file) const = 0;
        [[nodiscard]] virtual juce::String trashDisplayName() const = 0;

        [[nodiscard]] static const PluginRemovalOsAdapter& platformDefault();
    };

    /** True when `pathOrId` refers to any built-in Mr effect or synth (always strictly out of scope). */
    [[nodiscard]] bool isBuiltInPluginIdentifierOrPath (const juce::String& pathOrId);

    /** True ONLY for genuine plugin validation failures (never scanner launch failure or user cancellation). */
    [[nodiscard]] bool isGenuineValidationFailure (ProbeOutcome outcome) noexcept;

    /** Evaluates eligibility, safety constraints, suite impact, and available actions for one plugin. */
    [[nodiscard]] PluginRemovalEligibility evaluatePluginRemovalEligibility (
        const PluginEntry* entry,
        const PluginPolicyEntry& policyEntry,
        const juce::Array<juce::File>& configuredRoots,
        const std::vector<ScanRootStatus>& lastScanRoots,
        bool lastScanTruncated,
        const PluginCatalog& catalog,
        const PluginRemovalBusyState& busy,
        const PluginRemovalOsAdapter& os);

    /** Executes one confirmed removal operation after revalidating eligibility, busy state, and file identity.
        Never executes quarantined binaries. Never permanently deletes files. Never resets the global cache. */
    [[nodiscard]] PluginRemovalResult executePluginRemoval (
        PluginRemovalAction action,
        const PluginRemovalEligibility& prechecked,
        const juce::Array<juce::File>& configuredRoots,
        const std::vector<ScanRootStatus>& lastScanRoots,
        bool lastScanTruncated,
        PluginCatalog& catalog,
        PluginPolicy& policy,
        const PluginRemovalBusyState& busy,
        const PluginRemovalOsAdapter& os,
        const std::function<juce::Result()>& saveCatalogFn,
        const std::function<juce::Result()>& savePolicyFn);

    /** Reconciles affected plugin path(s) after the user returns from an external uninstall workflow.
        Distinguishes stillInstalled, removalPending, unavailable, and confirmedAbsent without global cache reset. */
    [[nodiscard]] UninstallReconcileReport reconcileAfterUninstall (
        const juce::StringArray& pathsToCheck,
        const juce::Array<juce::File>& configuredRoots,
        PluginCatalog& catalog,
        PluginPolicy& policy,
        const PluginRemovalOsAdapter& os,
        const std::function<juce::Result()>& saveCatalogFn,
        const std::function<juce::Result()>& savePolicyFn);

    /** Formats the full confirmation dialog message with every required metadata & impact disclosure. */
    [[nodiscard]] juce::String formatRemovalConfirmationText (
        PluginRemovalAction action,
        const PluginRemovalEligibility& elig,
        const juce::String& trashName);

    [[nodiscard]] juce::String removalActionName (PluginRemovalAction action);
}
