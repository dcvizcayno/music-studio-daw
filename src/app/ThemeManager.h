#pragma once

#include "Theme.h"

#include <ms/model/ThemeCodec.h>

#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ms::app
{
    /** Central runtime Theme Manager service (ADR-0195).
        Owns the Look catalog (14 read-only factory Looks + external user/imported JSON Looks),
        idempotent legacy `customLook` migration, atomic save/verify/backup/recovery,
        reversible 15-second Live Preview, managed-directory watching with debounce + polling
        fallback, optional opt-in `current-look.json` snapshot publishing, and single-source
        JUCE message-thread theme broadcast. Zero audio-thread work. */
    class ThemeManager final : private juce::Timer
    {
    public:
        enum class Origin { builtIn, user, imported };
        enum class EntryStatus { ok, contrastFailed, invalidFile, unsupportedVersion, missingFile };

        struct CatalogEntry
        {
            std::string id;
            Origin origin = Origin::builtIn;
            EntryStatus status = EntryStatus::ok;
            bool favorite = false;
            bool readOnly = true;
            model::theme::ThemeDocument theme;
            model::theme::ContrastReport contrast;
            std::vector<model::theme::FieldError> errors;
            juce::File file;
            std::string fileHash;
            std::string contentHash;
            juce::int64 modifiedMs = 0;
        };

        struct CatalogSnapshot
        {
            std::uint64_t generation = 0;
            std::vector<CatalogEntry> entries;
            std::string activeId = "studio-night";
            std::string previousActiveId;
            std::string preferredActiveId = "studio-night";
            bool fallbackActive = false;
            bool previewActive = false;
            std::optional<model::theme::ThemeDocument> previewTheme;
            int previewSecondsRemaining = 0;
            juce::String lastError;
            juce::File themesRoot;
            bool publishEnabled = false;
            juce::File publishFolder;
            std::int64_t lastPublishedGeneration = 0;
            juce::String lastPublishError;
            bool legacyCustomRepairAvailable = false;
            juce::String legacyCustomRaw;
            bool canUndoTrash = false;
            juce::String lastTrashedName;
        };

        struct ImportPlanItem
        {
            enum class ConflictKind { none, identicalToExisting, sameIdChangedContent, identicalToFactory, invalid };
            enum class Action { importNew, keepBothNewId, replaceExisting, skip };

            int sourceIndex = 0;
            std::string sourceLabel;
            std::optional<model::theme::ThemeDocument> theme;
            model::theme::ContrastReport contrast;
            std::vector<model::theme::FieldError> errors;
            ConflictKind conflict = ConflictKind::none;
            Action action = Action::importNew;
            std::string existingId;
            std::string diffSummary;
            bool glowRestored = false;
            bool replaceConfirmed = false;
        };

        struct ImportPlan
        {
            juce::File sourceFile;
            bool isPack = false;
            bool isLegacyReference = false;
            bool failedPackDefaultSkipped = false;
            std::vector<ImportPlanItem> items;
            std::vector<model::theme::FieldError> topLevelErrors;

            [[nodiscard]] bool hasAnyValid() const noexcept;
            [[nodiscard]] bool hasAnyErrors() const noexcept;
        };

        struct OperationResult
        {
            bool ok = false;
            std::string id;
            juce::String message;
            std::vector<model::theme::FieldError> errors;
            bool staleWriteConflict = false;
        };

        struct Listener
        {
            virtual ~Listener() = default;
            virtual void themeChanged (const CatalogSnapshot&) {}
            virtual void externalActiveThemeModified (const std::string& id,
                                                      const model::theme::ThemeDocument& updated,
                                                      const std::string& fileHash)
            {
                juce::ignoreUnused (id, updated, fileHash);
            }
        };

        /** Constructs a ThemeManager backed by `rootDir` (defaults to `<SettingsDir>/Themes`)
            and optional `settings` (`app.settings`). Injectable rootDir supports isolated tests. */
        explicit ThemeManager (juce::File rootDir = juce::File(), juce::PropertiesFile* settings = nullptr);
        ~ThemeManager() override;

        static ThemeManager* globalInstance() noexcept;
        static void setGlobalInstance (ThemeManager* instance) noexcept;

        void addListener (Listener* l);
        void removeListener (Listener* l);

        /** Initializes storage directories, loads index, scans User/, migrates legacy customLook
            idempotently, and activates the startup Look (or safe fallback if missing/broken). */
        void initialize (bool startWithFactoryLook = false);

        /** Rescans `Themes/User/` and refreshes the catalog snapshot. */
        void rescan();

        /** Enables/disables background polling + debounced live watching of `Themes/User/`. */
        void setWatchingEnabled (bool enabled);

        [[nodiscard]] CatalogSnapshot snapshot() const;
        [[nodiscard]] std::optional<CatalogEntry> findEntry (const std::string& id) const;
        [[nodiscard]] juce::File themesRoot() const noexcept { return rootDir; }
        [[nodiscard]] juce::File userThemesDir() const { return rootDir.getChildFile ("User"); }
        [[nodiscard]] juce::File backupsDir() const { return rootDir.getChildFile ("Backups"); }
        [[nodiscard]] juce::File trashDir() const { return rootDir.getChildFile ("Trash"); }
        [[nodiscard]] juce::File stagingDir() const { return rootDir.getChildFile ("Staging"); }
        [[nodiscard]] juce::File importJournalFile() const { return stagingDir().getChildFile ("import-journal.json"); }
        [[nodiscard]] juce::File indexFile() const { return rootDir.getChildFile ("index.json"); }

        /** Verifies that `target` resolves canonically inside `managedDir` without symlink escape. */
        [[nodiscard]] static bool isContainedInManagedDir (const juce::File& target, const juce::File& managedDir);

        /** Applies a validated Look by stable ID, updates `ms::ui::colour::*`, persists `look`
            in `app.settings`, publishes `current-look.json` if enabled, and broadcasts. */
        OperationResult applyConfirmedLook (const std::string& id, bool persist = true);
        /** Restores the previous confirmed Look (Undo Apply). */
        OperationResult undoApply();
        /** Resets Appearance back to factory default (`studio-night`). */
        OperationResult resetAppearance();

        /** Starts a reversible full-app live preview with a countdown (default 15s).
            Never writes `app.settings` or `current-look.json`. Rejects invalid drafts. */
        OperationResult startPreview (const model::theme::ThemeDocument& candidate, int durationSeconds = 15);
        /** Cancels active preview and restores the exact prior confirmed Look immediately. */
        void revertPreview (bool suppressExternalHash = false);
        [[nodiscard]] bool isPreviewActive() const noexcept { return state.previewActive; }
        [[nodiscard]] int previewSecondsRemaining() const noexcept { return state.previewSecondsRemaining; }

        /** Saves a valid user theme atomically with reread verification and backup of prior version.
            If `expectedFileHash` is non-empty and differs from disk, fails with `staleWriteConflict=true`. */
        OperationResult saveUserTheme (model::theme::ThemeDocument doc,
                                       const std::string& expectedFileHash = {},
                                       bool alsoApply = false,
                                       Origin origin = Origin::user);

        /** Duplicates any Look (built-in or user) into a new user file with a fresh `user.<uuid>` ID. */
        OperationResult duplicateLook (const std::string& sourceId, const std::string& newName = {});
        /** Renames a user/imported Look (display name only; keeps stable ID and increments revision). */
        OperationResult renameLook (const std::string& id, const std::string& newName);
        /** Toggles Favorite status in `index.json`. */
        bool setFavorite (const std::string& id, bool favorite);
        /** Moves a user/imported Look to managed `Trash/`. When deleting the active Look, selects and
            persists a safe replacement first; cancels removal if persistence fails. */
        OperationResult moveToTrash (const std::string& id);
        /** Restores the most recently trashed user Look back into `User/`. */
        OperationResult undoTrash();
        /** Restores the previous saved version from `Backups/` for a user Look. */
        OperationResult restorePreviousVersion (const std::string& id);
        [[nodiscard]] bool hasPreviousVersion (const std::string& id) const;

        /** Repairs an invalid legacy `customLook` string into a valid user Look file. */
        OperationResult repairLegacyCustomLook (const juce::String& name, const juce::String& codes, bool applyNow = false);

        /** Analyzes a single `.mrtheme.json`, pack `.mrthemes.json`, or legacy reference file for review.
            When a multi-entry pack contains any invalid entry, defaults all entries to `skip` and sets
            `failedPackDefaultSkipped = true` until the user explicitly selects the valid subset. */
        [[nodiscard]] ImportPlan analyzeImportFile (const juce::File& file) const;
        /** Explicitly opts into importing the valid subset of a failed pack as a separate confirmed
            transaction. Keeps invalid entries locked to `skip` and returns the count selected to import. */
        static int prepareFailedPackSubset (ImportPlan& plan);
        /** Commits user-approved import items using Staging + verification + on-disk rollback journal. */
        OperationResult commitImportPlan (const ImportPlan& plan);
        /** Replays and cleans up any interrupted `Themes/Staging/import-journal.json` on startup or tests:
            restores backed-up existing files, removes partially committed new files, deletes the journal,
            records a recovery note in `state.lastError`, and rescans cleanly. Returns true if recovered. */
        bool recoverInterruptedImportJournal();
        /** Suppresses repeat external-edit prompts for one exact file hash (persisted in `index.json`). */
        void suppressExternalHash (const std::string& fileHash);
        /** Returns human-readable field/style/token differences between two ThemeDocuments. */
        [[nodiscard]] static std::vector<std::string> describeDocumentDiff (const model::theme::ThemeDocument& base,
                                                                            const model::theme::ThemeDocument& updated);

        /** Exports one Look (factory Looks get a fresh `user.<uuid>` portable copy ID). */
        OperationResult exportSingleTheme (const std::string& id, const juce::File& destFile) const;
        /** Exports multiple Looks as one `.mrthemes.json` pack. */
        OperationResult exportThemePack (const std::vector<std::string>& ids,
                                         const std::string& packName,
                                         const juce::File& destFile) const;
        /** Returns exact UTF-8 JSON bytes that will leave the machine when exporting/sharing `id`. */
        [[nodiscard]] std::string buildExportPreviewJson (const std::string& id) const;

        /** Optional opt-in Publish confirmed Look (`current-look.json`). Off by default. */
        OperationResult setPublishConfig (bool enabled, const juce::File& exchangeFolder);
        void stopPublishing();
        OperationResult publishConfirmedLookNow();

        /** Callback hook invoked by MainComponent to refresh StudioLookAndFeel & all detached windows. */
        std::function<void()> onBroadcastLookChange;

        /** Exposed for tests: runs idempotent legacy `customLook` migration immediately. */
        void migrateLegacyCustomLook();
        /** Exposed for tests: forces one watcher poll cycle (with optional debounce bypass). */
        void pollWatchedDirectory (bool bypassDebounce = false);

    private:
        struct IndexData
        {
            std::set<std::string> favorites;
            std::map<std::string, Origin> origins;
            std::map<std::string, std::string> legacyMigrations;   ///< sourceFingerprint -> migrated user ID
            std::set<std::string> suppressedExternalHashes;
            std::int64_t publishGeneration = 0;
        };

        void timerCallback() override;
        void ensureDirectories();
        void loadIndex();
        bool saveIndex() const;
        void scanUserDirectory (bool detectExternalChanges);
        void syncUiAndBroadcast();
        bool atomicWriteVerified (const juce::File& target,
                                  const std::string& utf8,
                                  const std::function<bool (const std::string&)>& verifier,
                                  juce::String& errorOut) const;
        void writeLastKnownGood (const model::theme::ThemeDocument& doc) const;
        std::optional<model::theme::ThemeDocument> loadLastKnownGood (const std::string& id) const;
        model::theme::ThemeDocument makePortableCopy (const CatalogEntry& entry) const;

        juce::File rootDir;
        juce::PropertiesFile* appSettings = nullptr;
        IndexData index;
        CatalogSnapshot state;
        juce::ListenerList<Listener> listeners;

        // Watcher / debounce state (managed User/ dir only)
        bool watching = false;
        int tickCounter = 0;
        std::map<std::string, std::string> lastKnownFileStamps;
        std::map<std::string, std::string> selfWrittenHashes;
        bool pendingRescan = false;
        juce::int64 pendingRescanSinceMs = 0;
        std::string previewExternalFileHash;

        // Undo Trash state
        juce::File lastTrashedFile;
        std::string lastTrashedId;
        Origin lastTrashedOrigin = Origin::user;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ThemeManager)
    };
}
