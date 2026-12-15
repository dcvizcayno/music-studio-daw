#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ms::engine
{
    /** Why a third-party plugin was placed in Quarantine (ADR-0149). */
    enum class QuarantineReason
    {
        none,
        probeCrash,
        probeTimeout,
        hostCrashOnLoad,
        hostCrashOnStateRestore,
        hostCrashOnPrepare,
        hostCrashOnEditor,
        sandboxCrash,
        manual
    };

    [[nodiscard]] juce::String quarantineReasonToString (QuarantineReason);
    [[nodiscard]] QuarantineReason quarantineReasonFromString (const juce::String&);
    [[nodiscard]] juce::String quarantineReasonLabel (QuarantineReason);

    /** Canonical normalized lookup key for a plugin path (case-folded on Windows). */
    [[nodiscard]] juce::String normalizePluginPathKey (const juce::String& path);
    [[nodiscard]] std::string normalizePluginPathKeyUtf8 (const std::string& path);

    /** Durable user & recovery policy for one third-party plugin.
        Flags are strictly independent:
        - hidden: omitted from Browser/F8/menus; existing songs still load it.
        - disabled: blocked from loading everywhere; song slot + pluginState bytes preserved.
        - quarantined: blocked from loading due to crash/timeout or manual quarantine; song slot + pluginState preserved. */
    struct PluginPolicyEntry
    {
        juce::String path;
        juce::String stableId;
        bool hidden = false;
        bool disabled = false;
        bool quarantined = false;
        QuarantineReason quarantineReason = QuarantineReason::none;
        juce::String quarantineDetail;
        juce::String quarantinedAtUtc;
        juce::int64 quarantinedMtime = 0;
        juce::int64 quarantinedSize = 0;
        bool removedFromCatalog = false;
        juce::StringArray collections;

        [[nodiscard]] bool isDefault() const noexcept
        {
            return ! hidden && ! disabled && ! quarantined && ! removedFromCatalog
                   && quarantineReason == QuarantineReason::none
                   && quarantineDetail.isEmpty()
                   && collections.isEmpty();
        }
    };

    /** Local audit record of a user-initiated third-party plugin removal or reconciliation action (ADR-0149 Addendum). */
    struct PluginRemovalRecord
    {
        juce::String timestampUtc;
        juce::String action;    ///< "uninstall", "trash", "catalog_remove", "reconcile"
        juce::String path;
        juce::String name;
        juce::String vendor;
        juce::String format;
        juce::String stableId;
        juce::String result;    ///< "succeeded", "opened", "pending", "cancelled", "blocked", "failed", "absent", "still_installed", "unavailable"
        juce::String detail;
    };

    /** Diagnostic trace passed to the durable load-marker hook around live plugin operations. */
    struct PluginLoadTrace
    {
        std::string path;
        std::string name;
        std::string stage;   ///< "load", "restoreState", "prepare", "editor"
        std::string song;
    };

    /** Immutable policy snapshot passed to ProjectPlayer, Export, and TrackFreeze so every
        playback/render path enforces the exact same disabled/quarantined/Safe Recovery rules. */
    struct PluginLoadPolicy
    {
        std::set<std::string> blockedKeys;                     ///< normalized UTF-8 path keys
        std::map<std::string, std::string> blockedReasons;     ///< key -> short reason ("disabled", "quarantined")
        bool skipAllThirdParty = false;                        ///< Safe Song Recovery mode
        bool sandboxThirdParty = false;                        ///< Isolate third-party plugins in worker processes (ADR-0179)
        juce::File sandboxHelperExe;                           ///< Optional worker helper override (defaults to current executable)
        std::string songName;                                  ///< current song label for load marker
        std::function<void (const PluginLoadTrace&)> onBeforeStage;
        std::function<void()> onAfterStage;
        std::function<void (const std::string& pluginPath, const std::string& reason)> onSandboxCrash;

        [[nodiscard]] bool isBlocked (const std::string& pluginPath) const;
        [[nodiscard]] std::string blockReason (const std::string& pluginPath) const;
    };

    /** Durable user policy, quarantine records, and virtual collections stored separately from
        the rebuildable plugin-cache.json (ADR-0149). Never touches built-in "Mr " plugins. */
    class PluginPolicy
    {
    public:
        static constexpr int fileVersion = 1;

        /** When true, third-party plugins run in isolated out-of-process sandbox workers (ADR-0179). */
        bool sandboxThirdParty = false;

        [[nodiscard]] const PluginPolicyEntry* find (const juce::String& path, const juce::String& stableId = {}) const;
        [[nodiscard]] PluginPolicyEntry entryFor (const juce::String& path, const juce::String& stableId = {}) const;

        [[nodiscard]] bool isHidden (const juce::String& path, const juce::String& stableId = {}) const;
        [[nodiscard]] bool isDisabled (const juce::String& path, const juce::String& stableId = {}) const;
        [[nodiscard]] bool isQuarantined (const juce::String& path, const juce::String& stableId = {}) const;
        [[nodiscard]] bool isBlockedFromLoading (const juce::String& path, const juce::String& stableId = {}) const;
        [[nodiscard]] bool isVisibleInPickers (const juce::String& path, const juce::String& stableId = {}) const;

        [[nodiscard]] juce::StringArray collectionsOf (const juce::String& path, const juce::String& stableId = {}) const;
        [[nodiscard]] const juce::StringArray& allCollections() const noexcept { return collections; }
        [[nodiscard]] const std::map<juce::String, PluginPolicyEntry>& entries() const noexcept { return map; }
        [[nodiscard]] int quarantinedCount() const noexcept;
        [[nodiscard]] bool isRemovedFromCatalog (const juce::String& path, const juce::String& stableId = {}) const;

        bool setHidden (const juce::String& path, bool on, const juce::String& stableId = {});
        bool setDisabled (const juce::String& path, bool on, const juce::String& stableId = {});
        bool quarantine (const juce::String& path, QuarantineReason reason, const juce::String& detail,
                         const juce::String& stableId = {}, juce::int64 mtime = 0, juce::int64 size = 0);
        bool clearQuarantine (const juce::String& path, const juce::String& stableId = {});
        bool setRemovedFromCatalog (const juce::String& path, bool removed, const juce::String& stableId = {});

        /** Appends a local removal/reconciliation history record (newest first, capped at maxRemovalHistory). */
        static constexpr size_t maxRemovalHistory = 200;
        void recordRemoval (PluginRemovalRecord record);
        [[nodiscard]] const std::vector<PluginRemovalRecord>& removalHistory() const noexcept { return history; }

        bool addCollection (const juce::String& name);
        bool renameCollection (const juce::String& oldName, const juce::String& newName);
        bool removeCollection (const juce::String& name);
        bool setInCollection (const juce::String& path, const juce::String& collectionName, bool on, const juce::String& stableId = {});
        bool setCollections (const juce::String& path, const juce::StringArray& names, const juce::String& stableId = {});

        /** Builds an immutable load policy snapshot for live playback, offline export, or freeze. */
        [[nodiscard]] PluginLoadPolicy makeLoadPolicy (bool skipAllThirdParty = false, const std::string& songName = {}) const;

        [[nodiscard]] juce::var toVar() const;
        [[nodiscard]] static PluginPolicy fromVar (const juce::var&);

        /** Loads policy from disk. Malformed JSON is backed up to `<file>.corrupt.bak` rather than
            silently destroyed, and an empty policy is returned. */
        [[nodiscard]] juce::Result load (const juce::File& file);
        /** Writes atomically via a sibling temporary file + replace. */
        [[nodiscard]] juce::Result save (const juce::File& file) const;

        /** Default path: <app data>/Music Studio/plugin-policy.json. */
        [[nodiscard]] static juce::File defaultPolicyFile();

    private:
        [[nodiscard]] juce::String resolveKey (const juce::String& path, const juce::String& stableId) const;
        PluginPolicyEntry& ensureEntry (const juce::String& path, const juce::String& stableId);
        void pruneIfDefault (const juce::String& key);

        juce::StringArray collections;
        std::map<juce::String, PluginPolicyEntry> map;   // normalized path key -> entry
        std::vector<PluginRemovalRecord> history;        // newest first
    };
}
