#include <ThemeManager.h>
#include <views/LooksView.h>

#include <ms/model/ThemeCodec.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ms;
using namespace ms::app;
using namespace ms::model::theme;

namespace
{
    struct IsolatedEnv
    {
        juce::File root;
        juce::File themesDir;
        juce::File settingsFile;
        juce::File exchangeDir;

        IsolatedEnv()
        {
            root = juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("ms-theme-mgr-test-" + juce::Uuid().toString().substring (0, 12));
            REQUIRE (root.createDirectory());
            themesDir = root.getChildFile ("Themes");
            settingsFile = root.getChildFile ("app.settings");
            exchangeDir = root.getChildFile ("Exchange");
        }

        ~IsolatedEnv()
        {
            // Ensure read-only files/dirs are cleared before cleanup
            restoreWritable (root);
            root.deleteRecursively();
        }

        static void restoreWritable (const juce::File& f)
        {
            if (! f.exists())
                return;
            (void) f.setReadOnly (false, true);
            if (f.isDirectory())
            {
                for (const auto& child : f.findChildFiles (juce::File::findFilesAndDirectories, true))
                    (void) child.setReadOnly (false, true);
            }
        }

        std::unique_ptr<juce::PropertiesFile> openSettings() const
        {
            juce::PropertiesFile::Options opts;
            opts.applicationName = "app";
            opts.filenameSuffix = ".settings";
            return std::make_unique<juce::PropertiesFile> (settingsFile, opts);
        }
    };

    ThemeDocument makeValidUserTheme (const std::string& name,
                                      model::palette::Argb accent = 0xFF62E2C3u,
                                      const std::string& creator = "Test Author",
                                      std::vector<std::string> tags = { "dark", "studio" })
    {
        ThemeDocument doc;
        const auto factories = ui::factoryThemeDocuments();
        REQUIRE (factories.size() == 14u);
        for (const auto& f : factories)
        {
            if (f.id == "high-contrast")
            {
                doc = f;
                break;
            }
        }
        doc.id = generateUserThemeId();
        doc.revision = 1;
        doc.name = name;
        doc.description = "Custom test look derived from High Contrast";
        doc.creator = creator;
        doc.tags = std::move (tags);
        doc.colours["accent"] = accent;
        doc.colours["accentSoft"] = (accent & 0x00FFFFFFu) | 0x33000000u;
        doc.colours["onAccent"] = model::palette::textOn (accent);
        return doc;
    }

    int countEntriesWithOrigin (const ThemeManager::CatalogSnapshot& snap, ThemeManager::Origin origin)
    {
        int n = 0;
        for (const auto& e : snap.entries)
            if (e.origin == origin)
                ++n;
        return n;
    }
}

TEST_CASE ("TM-01: Upgrade from every original Look + idempotent legacy customLook migration, missing settings, and corrupt customLook",
           "[themeManager][tm01]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    SECTION ("Missing settings defaults cleanly to studio-night without synthesizing a custom Look")
    {
        IsolatedEnv env;
        auto settings = env.openSettings();
        settings->setValue ("unrelatedPref", "keep-me-123");
        settings->saveIfNeeded();

        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();
        const auto snap = mgr.snapshot();
        CHECK (snap.activeId == "studio-night");
        CHECK_FALSE (snap.fallbackActive);
        CHECK_FALSE (snap.legacyCustomRepairAvailable);
        CHECK (countEntriesWithOrigin (snap, ThemeManager::Origin::builtIn) == 14);
        CHECK (countEntriesWithOrigin (snap, ThemeManager::Origin::user) == 0);
        CHECK (settings->getValue ("unrelatedPref") == "keep-me-123");
    }

    SECTION ("Every original built-in Look survives upgrade with exact ID, tokens, and Afterglow glow")
    {
        for (const char* fid : reservedFactoryIds())
        {
            IsolatedEnv env;
            {
                auto settings = env.openSettings();
                settings->setValue ("look", juce::String (fid));
                settings->saveIfNeeded();
            }
            auto settings = env.openSettings();
            ThemeManager mgr (env.themesDir, settings.get());
            mgr.initialize();
            const auto snap = mgr.snapshot();
            INFO ("Factory Look ID: " << fid);
            CHECK (snap.activeId == fid);
            CHECK_FALSE (snap.fallbackActive);
            CHECK (ui::currentLook().id == juce::String (fid));
            if (std::string_view (fid) == "afterglow")
                CHECK (ui::currentLook().glow == true);
        }
    }

    SECTION ("Valid legacy customLook migrates idempotently, remaps selected 'custom', and deleted migrated Look is not resurrected")
    {
        IsolatedEnv env;
        {
            auto settings = env.openSettings();
            settings->setValue ("look", "custom");
            settings->setValue ("customLook", "Legacy Teal\n#0B1517 #5FE3C0");
            settings->setValue ("songsFolder", "C:/FakeSongs");
            settings->saveIfNeeded();
        }

        std::string migratedId;
        {
            auto settings = env.openSettings();
            ThemeManager mgr (env.themesDir, settings.get());
            mgr.initialize();

            const auto snap = mgr.snapshot();
            CHECK (countEntriesWithOrigin (snap, ThemeManager::Origin::user) == 1);
            CHECK (isUserThemeId (snap.activeId));
            migratedId = snap.activeId;

            const auto entry = mgr.findEntry (migratedId);
            REQUIRE (entry.has_value());
            CHECK (entry->theme.name == "Legacy Teal");
            CHECK (entry->status == ThemeManager::EntryStatus::ok);
            CHECK (entry->file.existsAsFile());
            // Legacy customLook key preserved for rollback, and 'look' remapped to migrated user ID
            CHECK (settings->getValue ("customLook").startsWith ("Legacy Teal"));
            CHECK (settings->getValue ("look") == juce::String (migratedId));
            CHECK (settings->getValue ("songsFolder") == "C:/FakeSongs");
        }

        // Second launch (repeat upgrade twice): MUST NOT create a duplicate
        {
            auto settings = env.openSettings();
            ThemeManager mgr (env.themesDir, settings.get());
            mgr.initialize();
            mgr.migrateLegacyCustomLook();

            const auto snap = mgr.snapshot();
            CHECK (countEntriesWithOrigin (snap, ThemeManager::Origin::user) == 1);
            CHECK (snap.activeId == migratedId);

            // Deliberately delete the migrated theme
            const auto delRes = mgr.moveToTrash (migratedId);
            REQUIRE (delRes.ok);
            CHECK (countEntriesWithOrigin (mgr.snapshot(), ThemeManager::Origin::user) == 0);
        }

        // Third launch after deliberate deletion: MUST NOT resurrect the deleted migrated theme!
        {
            auto settings = env.openSettings();
            ThemeManager mgr (env.themesDir, settings.get());
            mgr.initialize();
            CHECK (countEntriesWithOrigin (mgr.snapshot(), ThemeManager::Origin::user) == 0);
        }
    }

    SECTION ("Unselected legacy customLook is migrated without stealing active factory selection")
    {
        IsolatedEnv env;
        {
            auto settings = env.openSettings();
            settings->setValue ("look", "high-contrast");
            settings->setValue ("customLook", "Unselected Rose\n#16101A #FF8FB1");
            settings->saveIfNeeded();
        }
        auto settings = env.openSettings();
        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();

        const auto snap = mgr.snapshot();
        CHECK (snap.activeId == "high-contrast");
        CHECK (countEntriesWithOrigin (snap, ThemeManager::Origin::user) == 1);
    }

    SECTION ("Corrupt legacy customLook is preserved untouched and offers explicit repair")
    {
        IsolatedEnv env;
        {
            auto settings = env.openSettings();
            settings->setValue ("look", "custom");
            settings->setValue ("customLook", "Broken Custom\nnot-a-hex-code #zzzzzz");
            settings->saveIfNeeded();
        }
        auto settings = env.openSettings();
        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();

        const auto snap = mgr.snapshot();
        CHECK (snap.legacyCustomRepairAvailable == true);
        CHECK (snap.legacyCustomRaw.contains ("not-a-hex-code"));
        CHECK (settings->getValue ("customLook") == "Broken Custom\nnot-a-hex-code #zzzzzz");
        // Falls back safely to studio-night without crashing
        CHECK (snap.activeId == "studio-night");

        const auto repaired = mgr.repairLegacyCustomLook ("Repaired Teal", "#0B1517 #5FE3C0", true);
        REQUIRE (repaired.ok);
        CHECK (isUserThemeId (repaired.id));
        CHECK (mgr.snapshot().activeId == repaired.id);
    }
}

TEST_CASE ("TM-02 & TM-15: All 14 factory Looks + 100 and 250+ personal themes, stable ID resolution, Soft accents, and Afterglow glow",
           "[themeManager][tm02][tm15]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();

    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    // Verify all 14 factory Looks present with zero duplicate IDs, exact Soft accents, and unchanged Afterglow glow
    {
        const auto snap = mgr.snapshot();
        REQUIRE (snap.entries.size() == 14u);
        std::set<std::string> ids;
        for (const auto& e : snap.entries)
        {
            CHECK (ids.insert (e.id).second);
            CHECK (e.readOnly);
            CHECK (e.origin == ThemeManager::Origin::builtIn);
            CHECK (e.contrast.passes());
        }

        const auto paperSoft = mgr.findEntry ("paper-atelier-soft");
        const auto gallerySoft = mgr.findEntry ("gallery-soft");
        const auto linenSoft = mgr.findEntry ("linen-soft");
        const auto porcelain = mgr.findEntry ("porcelain");
        const auto afterglow = mgr.findEntry ("afterglow");
        REQUIRE (paperSoft.has_value());
        REQUIRE (gallerySoft.has_value());
        REQUIRE (linenSoft.has_value());
        REQUIRE (porcelain.has_value());
        REQUIRE (afterglow.has_value());

        CHECK (paperSoft->theme.colours.at ("accent") == 0xFFA83814u);
        CHECK (gallerySoft->theme.colours.at ("accent") == 0xFF224AE0u);
        CHECK (linenSoft->theme.colours.at ("accent") == 0xFF22593Eu);
        CHECK (porcelain->theme.colours.at ("accent") == 0xFF086E68u);
        CHECK (afterglow->theme.glow == true);
    }

    // Write 100 personal themes directly into User/ and verify scale, search/filter/sort, and card 15+ access
    std::vector<std::string> createdIds;
    createdIds.reserve (260);
    auto createBatch = [&] (int startIdx, int count)
    {
        for (int i = startIdx; i < startIdx + count; ++i)
        {
            auto doc = makeValidUserTheme ("Personal Look " + std::to_string (i),
                                           (i % 2 == 0) ? 0xFF62E2C3u : 0xFFFFD400u,
                                           (i % 3 == 0) ? "Creator Alpha" : "Creator Beta",
                                           { (i % 5 == 0) ? "favorite-tag" : "studio", "batch" });
            const auto file = mgr.userThemesDir().getChildFile (juce::String (doc.id) + ".mrtheme.json");
            REQUIRE (file.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (doc).c_str())));
            createdIds.push_back (doc.id);
        }
    };

    createBatch (1, 100);
    mgr.rescan();
    {
        const auto snap = mgr.snapshot();
        REQUIRE (snap.entries.size() == 114u);
        // Card 15 (first personal look) and last card (114th) are both resolvable by stable ID
        REQUIRE (mgr.applyConfirmedLook (createdIds.front()).ok);
        CHECK (mgr.snapshot().activeId == createdIds.front());
        REQUIRE (mgr.applyConfirmedLook (createdIds.back()).ok);
        CHECK (mgr.snapshot().activeId == createdIds.back());
    }

    // Scale to 260 personal themes (274 total > 250): zero duplicate IDs, stable ID resolution after reorder/sort
    createBatch (101, 160);
    mgr.rescan();
    {
        const auto snap = mgr.snapshot();
        REQUIRE (snap.entries.size() == 274u);

        std::set<std::string> ids;
        for (const auto& e : snap.entries)
            CHECK (ids.insert (e.id).second);

        // Search by name / creator / tag works cleanly on the 274-item catalog
        int creatorAlphaCount = 0;
        int favoriteTagCount = 0;
        for (const auto& e : snap.entries)
        {
            if (e.theme.creator == "Creator Alpha")
                ++creatorAlphaCount;
            if (std::find (e.theme.tags.begin(), e.theme.tags.end(), "favorite-tag") != e.theme.tags.end())
                ++favoriteTagCount;
        }
        CHECK (creatorAlphaCount > 80);
        CHECK (favoriteTagCount == 52);

        // Selecting the 260th personal theme by stable ID works with zero command-ID collision
        const auto& lastId = createdIds.back();
        REQUIRE (mgr.applyConfirmedLook (lastId).ok);
        CHECK (mgr.snapshot().activeId == lastId);
        CHECK (ui::currentLook().id == juce::String (lastId));
        CHECK (ui::looks().size() == 274u);
    }
}

TEST_CASE ("TM-03: Duplicate High Contrast -> edit -> Save As -> rename -> favorite -> apply -> offline reload -> safe delete + Undo Trash",
           "[themeManager][tm03]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    std::string savedAsId;
    std::string dupId;

    {
        auto settings = env.openSettings();
        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();

        // Start on High Contrast; verify read-only protection on built-in
        REQUIRE (mgr.applyConfirmedLook ("high-contrast").ok);
        const auto hcBefore = mgr.findEntry ("high-contrast");
        REQUIRE (hcBefore.has_value());
        CHECK_FALSE (mgr.renameLook ("high-contrast", "Hacked").ok);
        CHECK_FALSE (mgr.moveToTrash ("high-contrast").ok);

        // 1. Duplicate High Contrast
        const auto dupRes = mgr.duplicateLook ("high-contrast", "Midnight Mint Draft");
        REQUIRE (dupRes.ok);
        dupId = dupRes.id;
        CHECK (isUserThemeId (dupId));
        CHECK (dupId != "high-contrast");

        // 2. Edit accent & name -> Save As with fresh ID
        auto draft = mgr.findEntry (dupId)->theme;
        draft.id = generateUserThemeId();   // Save As always creates a new ID
        draft.name = "Midnight Mint";
        draft.colours["accent"] = 0xFF62E2C3u;
        draft.colours["accentSoft"] = 0x3362E2C3u;
        draft.colours["playhead"] = 0xFFB7F6E6u;
        const auto saveAsRes = mgr.saveUserTheme (draft, {}, false, ThemeManager::Origin::user);
        REQUIRE (saveAsRes.ok);
        savedAsId = saveAsRes.id;
        CHECK (savedAsId != dupId);

        // 3. Rename changes display name only, keeps stable ID, increments revision
        const int revBefore = mgr.findEntry (savedAsId)->theme.revision;
        const auto renRes = mgr.renameLook (savedAsId, "Midnight Mint Pro");
        REQUIRE (renRes.ok);
        const auto afterRename = mgr.findEntry (savedAsId);
        REQUIRE (afterRename.has_value());
        CHECK (afterRename->id == savedAsId);
        CHECK (afterRename->theme.name == "Midnight Mint Pro");
        CHECK (afterRename->theme.revision == revBefore + 1);

        // 4. Favorite + Apply
        CHECK (mgr.setFavorite (savedAsId, true));
        REQUIRE (mgr.applyConfirmedLook (savedAsId).ok);
        CHECK (mgr.snapshot().activeId == savedAsId);
        CHECK (ui::colour::accent == juce::Colour (0xFF62E2C3u));
        CHECK (ui::colour::accentSoft == juce::Colour (0x3362E2C3u));

        // High Contrast original remains untouched
        const auto hcAfter = mgr.findEntry ("high-contrast");
        REQUIRE (hcAfter.has_value());
        CHECK (hcAfter->theme.colours == hcBefore->theme.colours);
    }

    // 5. Offline reload in a fresh ThemeManager instance
    {
        auto settings = env.openSettings();
        ThemeManager reloaded (env.themesDir, settings.get());
        reloaded.initialize();

        const auto snap = reloaded.snapshot();
        CHECK (snap.activeId == savedAsId);
        const auto entry = reloaded.findEntry (savedAsId);
        REQUIRE (entry.has_value());
        CHECK (entry->theme.name == "Midnight Mint Pro");
        CHECK (entry->favorite == true);
        CHECK (entry->theme.colours.at ("accent") == 0xFF62E2C3u);
        CHECK (entry->theme.colours.at ("accentSoft") == 0x3362E2C3u);

        // 6. Safe delete of active theme: replacement-first persisted, then file moved to Trash
        const auto delRes = reloaded.moveToTrash (savedAsId);
        REQUIRE (delRes.ok);
        CHECK (reloaded.snapshot().activeId != savedAsId);
        CHECK (settings->getValue ("look") == juce::String (reloaded.snapshot().activeId));
        CHECK_FALSE (reloaded.findEntry (savedAsId).has_value());
        CHECK (reloaded.snapshot().canUndoTrash == true);

        // 7. Undo Trash restores the deleted file back into User/
        const auto undoRes = reloaded.undoTrash();
        REQUIRE (undoRes.ok);
        CHECK (undoRes.id == savedAsId);
        const auto restored = reloaded.findEntry (savedAsId);
        REQUIRE (restored.has_value());
        CHECK (restored->theme.name == "Midnight Mint Pro");
        CHECK (restored->file.existsAsFile());
    }
}

TEST_CASE ("TM-06: Atomic write, backup recovery, stale write guard, corrupt index rebuild, deleted active fallback, read-only handling, and external watcher",
           "[themeManager][tm06]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    SECTION ("Backup + restorePreviousVersion + stale write conflict detection")
    {
        IsolatedEnv env;
        auto settings = env.openSettings();
        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();

        auto doc = makeValidUserTheme ("Backup Test", 0xFF62E2C3u);
        REQUIRE (mgr.saveUserTheme (doc, {}, true).ok);
        const auto entryV1 = mgr.findEntry (doc.id);
        REQUIRE (entryV1.has_value());
        const std::string hashV1 = entryV1->fileHash;

        // Edit to V2 -> creates backup of V1
        auto docV2 = entryV1->theme;
        docV2.colours["accent"] = 0xFFFF8FB1u;
        docV2.colours["accentSoft"] = 0x33FF8FB1u;
        REQUIRE (mgr.saveUserTheme (docV2, hashV1, true).ok);
        CHECK (mgr.hasPreviousVersion (doc.id));
        CHECK (mgr.findEntry (doc.id)->theme.colours.at ("accent") == 0xFFFF8FB1u);

        // Stale write with old hashV1 MUST be rejected with staleWriteConflict
        auto staleDoc = docV2;
        staleDoc.name = "Stale Overwrite";
        const auto staleRes = mgr.saveUserTheme (staleDoc, hashV1, false);
        CHECK_FALSE (staleRes.ok);
        CHECK (staleRes.staleWriteConflict == true);

        // Restore Previous Version recovers V1 accent
        const auto restoreRes = mgr.restorePreviousVersion (doc.id);
        REQUIRE (restoreRes.ok);
        CHECK (mgr.findEntry (doc.id)->theme.colours.at ("accent") == 0xFF62E2C3u);
    }

    SECTION ("Corrupt index.json rebuilds cleanly without losing user palettes")
    {
        IsolatedEnv env;
        std::string savedId;
        {
            auto settings = env.openSettings();
            ThemeManager mgr (env.themesDir, settings.get());
            mgr.initialize();
            auto doc = makeValidUserTheme ("Index Rebuild Survivor", 0xFF5FE3C0u);
            REQUIRE (mgr.saveUserTheme (doc, {}, true).ok);
            savedId = doc.id;
            REQUIRE (mgr.indexFile().replaceWithText ("{{{corrupt index json!!!"));
        }

        auto settings = env.openSettings();
        ThemeManager reloaded (env.themesDir, settings.get());
        reloaded.initialize();
        const auto entry = reloaded.findEntry (savedId);
        REQUIRE (entry.has_value());
        CHECK (entry->theme.name == "Index Rebuild Survivor");
        CHECK (reloaded.snapshot().activeId == savedId);
    }

    SECTION ("Deleted active user file falls back to last-known-good or Studio Night preserving preferredActiveId")
    {
        IsolatedEnv env;
        std::string savedId;
        {
            auto settings = env.openSettings();
            ThemeManager mgr (env.themesDir, settings.get());
            mgr.initialize();
            auto doc = makeValidUserTheme ("Vanishing Theme", 0xFF62E2C3u);
            REQUIRE (mgr.saveUserTheme (doc, {}, true).ok);
            savedId = doc.id;
            // Remove BOTH the user file and its backup snapshot to force Studio Night fallback
            REQUIRE (mgr.findEntry (savedId)->file.deleteFile());
            mgr.backupsDir().deleteRecursively();
        }

        auto settings = env.openSettings();
        ThemeManager reloaded (env.themesDir, settings.get());
        reloaded.initialize();
        const auto snap = reloaded.snapshot();
        CHECK (snap.activeId == "studio-night");
        CHECK (snap.preferredActiveId == savedId);
        CHECK (snap.fallbackActive == true);
        // Active app.settings look preference is NOT clobbered so recovery can find it
        CHECK (settings->getValue ("look") == juce::String (savedId));
    }

    SECTION ("Read-only target file failure leaves prior valid file and selection intact")
    {
        IsolatedEnv env;
        auto settings = env.openSettings();
        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();

        auto doc = makeValidUserTheme ("ReadOnly Guard", 0xFF62E2C3u);
        REQUIRE (mgr.saveUserTheme (doc, {}, true).ok);
        const auto targetFile = mgr.findEntry (doc.id)->file;
        REQUIRE (targetFile.existsAsFile());
        REQUIRE (targetFile.setReadOnly (true, false));

        auto modified = mgr.findEntry (doc.id)->theme;
        modified.name = "Should Fail On ReadOnly";
        const auto res = mgr.saveUserTheme (modified, {}, false);
        // On Windows, replacing a read-only file fails cleanly without corrupting the original
        if (! res.ok)
        {
            CHECK (mgr.findEntry (doc.id)->theme.name == "ReadOnly Guard");
            CHECK (mgr.snapshot().activeId == doc.id);
        }
        (void) targetFile.setReadOnly (false, false);
    }

    SECTION ("External edit watcher refreshes inactive files, notifies active file, and suppresses rejected hash")
    {
        IsolatedEnv env;
        auto settings = env.openSettings();
        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();

        auto activeDoc = makeValidUserTheme ("Active External", 0xFF62E2C3u);
        auto inactiveDoc = makeValidUserTheme ("Inactive External", 0xFFFFD400u);
        REQUIRE (mgr.saveUserTheme (activeDoc, {}, true).ok);
        REQUIRE (mgr.saveUserTheme (inactiveDoc, {}, false).ok);

        struct WatchListener final : ThemeManager::Listener
        {
            int externalActiveCalls = 0;
            std::string lastExternalId;
            std::string lastExternalHash;
            void externalActiveThemeModified (const std::string& id, const ThemeDocument&, const std::string& hash) override
            {
                ++externalActiveCalls;
                lastExternalId = id;
                lastExternalHash = hash;
            }
        } listener;
        mgr.addListener (&listener);

        // Path containment check
        CHECK (ThemeManager::isContainedInManagedDir (mgr.userThemesDir().getChildFile ("ok.mrtheme.json"), mgr.userThemesDir()));
        CHECK_FALSE (ThemeManager::isContainedInManagedDir (env.root.getChildFile ("outside.mrtheme.json"), mgr.userThemesDir()));

        // External edit to inactive file refreshes card without firing active preview prompt
        auto editedInactive = mgr.findEntry (inactiveDoc.id)->theme;
        editedInactive.name = "Inactive Updated Externally";
        const auto inFile = mgr.findEntry (inactiveDoc.id)->file;
        REQUIRE (inFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (editedInactive).c_str())));
        mgr.pollWatchedDirectory (true);
        CHECK (mgr.findEntry (inactiveDoc.id)->theme.name == "Inactive Updated Externally");
        CHECK (listener.externalActiveCalls == 0);

        // External edit to active file triggers listener notification (and/or preview)
        auto editedActive = mgr.findEntry (activeDoc.id)->theme;
        editedActive.colours["accent"] = 0xFFFF9A4Du;
        editedActive.colours["accentSoft"] = 0x33FF9A4Du;
        const auto actFile = mgr.findEntry (activeDoc.id)->file;
        REQUIRE (actFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (editedActive).c_str())));
        mgr.pollWatchedDirectory (true);
        CHECK (listener.externalActiveCalls == 1);
        CHECK (listener.lastExternalId == activeDoc.id);

        // Rejecting preview with suppressExternalHash=true suppresses repeat prompts for that exact file hash
        mgr.revertPreview (true);
        mgr.pollWatchedDirectory (true);
        CHECK (listener.externalActiveCalls == 1);

        mgr.removeListener (&listener);
    }
}

TEST_CASE ("TM-07 & TM-12 & TM-13: Reversible Live Preview, single active ID sync, Undo Apply, and settings preservation",
           "[themeManager][tm07][tm12][tm13]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();
    settings->setValue ("audioBuffer", 256);
    settings->saveIfNeeded();

    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    REQUIRE (mgr.applyConfirmedLook ("high-contrast").ok);
    const auto hcAccent = ui::colour::accent;
    CHECK (settings->getValue ("look") == "high-contrast");

    // Start reversible live preview of Midnight Mint
    auto mint = makeValidUserTheme ("Midnight Mint Preview", 0xFF62E2C3u);
    const auto prevRes = mgr.startPreview (mint, 15);
    REQUIRE (prevRes.ok);
    CHECK (mgr.isPreviewActive());
    CHECK (mgr.previewSecondsRemaining() == 15);
    CHECK (ui::colour::accent == juce::Colour (0xFF62E2C3u));
    // Preview MUST NEVER write app.settings!
    CHECK (settings->getValue ("look") == "high-contrast");
    CHECK (mgr.snapshot().activeId == "high-contrast");

    // Invalid contrast draft MUST be rejected from full-app live preview
    auto invalidDraft = mint;
    invalidDraft.colours["text"] = 0xFF000000u;
    CHECK_FALSE (mgr.startPreview (invalidDraft, 15).ok);

    // Revert preview (Escape / Cancel / close) restores exact prior confirmed Look
    mgr.revertPreview();
    CHECK_FALSE (mgr.isPreviewActive());
    CHECK (ui::colour::accent == hcAccent);
    CHECK (ui::currentLook().id == "high-contrast");

    // Interrupted preview followed by restart loads confirmed High Contrast, NEVER the preview
    REQUIRE (mgr.startPreview (mint, 15).ok);
    {
        auto freshSettings = env.openSettings();
        ThemeManager restarted (env.themesDir, freshSettings.get());
        restarted.initialize();
        CHECK (restarted.snapshot().activeId == "high-contrast");
        CHECK_FALSE (restarted.isPreviewActive());
        CHECK (ui::colour::accent == hcAccent);
    }

    // TM-13: Quick switch (View -> Look) then Theme Manager switch keep one single active ID + Undo Apply + unrelated prefs intact
    REQUIRE (mgr.applyConfirmedLook ("porcelain").ok);
    CHECK (mgr.snapshot().activeId == "porcelain");
    CHECK (settings->getValue ("look") == "porcelain");

    REQUIRE (mgr.applyConfirmedLook ("linen-soft").ok);
    CHECK (mgr.snapshot().activeId == "linen-soft");
    CHECK (settings->getValue ("look") == "linen-soft");

    REQUIRE (mgr.undoApply().ok);
    CHECK (mgr.snapshot().activeId == "porcelain");
    CHECK (settings->getValue ("look") == "porcelain");

    REQUIRE (mgr.resetAppearance().ok);
    CHECK (mgr.snapshot().activeId == "studio-night");
    CHECK (settings->getValue ("audioBuffer") == "256");
}

TEST_CASE ("TM-14: Opt-in current-look.json publishing (off, on, no preview leak, read-only resilience, Stop Publishing)",
           "[themeManager][tm14]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();
    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    const auto snapshotFile = env.exchangeDir.getChildFile ("current-look.json");

    // 1. Publishing OFF by default -> no file written
    REQUIRE (mgr.applyConfirmedLook ("high-contrast").ok);
    CHECK_FALSE (snapshotFile.existsAsFile());
    CHECK_FALSE (mgr.snapshot().publishEnabled);

    // 2. Enable publishing -> writes generation 1 with deterministic user.<uuid> copy ID for factory Look
    REQUIRE (env.exchangeDir.createDirectory());
    const auto pubOn = mgr.setPublishConfig (true, env.exchangeDir);
    REQUIRE (pubOn.ok);
    REQUIRE (snapshotFile.existsAsFile());
    {
        const auto parsed = parseSnapshotJson (snapshotFile.loadFileAsString().toStdString(), "current-look.json");
        REQUIRE (parsed.ok());
        CHECK (parsed.snapshot->generation == 1);
        CHECK (parsed.snapshot->theme.id == deterministicFactoryCopyId ("high-contrast"));
        CHECK (isUserThemeId (parsed.snapshot->theme.id));
        // Original DAW active ID stays registered factory ID
        CHECK (mgr.snapshot().activeId == "high-contrast");
    }

    // 3. Live Preview MUST NEVER leak into current-look.json
    auto mint = makeValidUserTheme ("Preview No Leak", 0xFF62E2C3u);
    REQUIRE (mgr.startPreview (mint, 15).ok);
    {
        const auto parsed = parseSnapshotJson (snapshotFile.loadFileAsString().toStdString(), "current-look.json");
        REQUIRE (parsed.ok());
        CHECK (parsed.snapshot->generation == 1);
        CHECK (parsed.snapshot->theme.name == "High Contrast");
    }
    mgr.revertPreview();

    // 4. Confirming another Look increments generation monotonically to 2
    REQUIRE (mgr.applyConfirmedLook ("porcelain").ok);
    {
        const auto parsed = parseSnapshotJson (snapshotFile.loadFileAsString().toStdString(), "current-look.json");
        REQUIRE (parsed.ok());
        CHECK (parsed.snapshot->generation == 2);
        CHECK (parsed.snapshot->theme.id == deterministicFactoryCopyId ("porcelain"));
    }

    // 5. Read-only target leaves prior valid snapshot intact
    const auto priorContent = snapshotFile.loadFileAsString();
    REQUIRE (snapshotFile.setReadOnly (true, false));
    REQUIRE (mgr.applyConfirmedLook ("afterglow").ok);
    if (mgr.snapshot().lastPublishError.isNotEmpty())
        CHECK (snapshotFile.loadFileAsString() == priorContent);
    (void) snapshotFile.setReadOnly (false, false);

    // 6. Stop Publishing disables further writes
    mgr.stopPublishing();
    CHECK_FALSE (mgr.snapshot().publishEnabled);
    const auto afterStopContent = snapshotFile.loadFileAsString();
    REQUIRE (mgr.applyConfirmedLook ("linen-soft").ok);
    CHECK (snapshotFile.loadFileAsString() == afterStopContent);
}

TEST_CASE ("TM-04 Manager: Export single/pack/preview and Import review/commit with conflict handling",
           "[themeManager][tm04]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();
    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    // Factory export gets fresh user.<uuid> ID and zero private paths
    const auto previewJson = mgr.buildExportPreviewJson ("high-contrast");
    const auto parsedPreview = parseThemeJson (previewJson, "preview.mrtheme.json");
    REQUIRE (parsedPreview.okWithContrast());
    CHECK (isUserThemeId (parsedPreview.theme->id));
    CHECK (previewJson.find ("app.settings") == std::string::npos);

    const auto exportedSingle = env.root.getChildFile ("hc-export.mrtheme.json");
    REQUIRE (mgr.exportSingleTheme ("high-contrast", exportedSingle).ok);
    REQUIRE (exportedSingle.existsAsFile());

    // Also save & export a distinct user Look (Midnight Mint) so receiver imports it as new
    auto mintDoc = makeValidUserTheme ("Midnight Mint Share", 0xFF62E2C3u);
    REQUIRE (mgr.saveUserTheme (mintDoc, {}, false).ok);
    const auto exportedMint = env.root.getChildFile ("mint-export.mrtheme.json");
    REQUIRE (mgr.exportSingleTheme (mintDoc.id, exportedMint).ok);
    REQUIRE (exportedMint.existsAsFile());

    // Analyze + commit import plan into a fresh isolated profile
    IsolatedEnv receiverEnv;
    auto rxSettings = receiverEnv.openSettings();
    ThemeManager rxMgr (receiverEnv.themesDir, rxSettings.get());
    rxMgr.initialize();

    // Unmodified factory export matches existing factory content and skips by default
    const auto factoryPlan = rxMgr.analyzeImportFile (exportedSingle);
    REQUIRE (factoryPlan.items.size() == 1u);
    CHECK ((factoryPlan.items[0].conflict == ThemeManager::ImportPlanItem::ConflictKind::identicalToExisting
            || factoryPlan.items[0].conflict == ThemeManager::ImportPlanItem::ConflictKind::identicalToFactory));
    CHECK (factoryPlan.items[0].action == ThemeManager::ImportPlanItem::Action::skip);

    // Distinct user theme defaults to importNew
    auto plan = rxMgr.analyzeImportFile (exportedMint);
    REQUIRE (plan.hasAnyValid());
    REQUIRE (plan.items.size() == 1u);
    CHECK (plan.items[0].action == ThemeManager::ImportPlanItem::Action::importNew);
    REQUIRE (rxMgr.commitImportPlan (plan).ok);
    CHECK (countEntriesWithOrigin (rxMgr.snapshot(), ThemeManager::Origin::imported) == 1);

    // Importing unchanged file again detects identicalToExisting and skips by default
    const auto planDup = rxMgr.analyzeImportFile (exportedMint);
    REQUIRE (planDup.items.size() == 1u);
    CHECK (planDup.items[0].conflict == ThemeManager::ImportPlanItem::ConflictKind::identicalToExisting);
    CHECK (planDup.items[0].action == ThemeManager::ImportPlanItem::Action::skip);

    // Export pack of 2 looks and verify round-trip
    const auto exportedPack = env.root.getChildFile ("two-looks.mrthemes.json");
    REQUIRE (mgr.exportThemePack ({ "afterglow", "porcelain" }, "Two Looks", exportedPack).ok);
    const auto packPlan = rxMgr.analyzeImportFile (exportedPack);
    CHECK (packPlan.isPack == true);
    REQUIRE (packPlan.items.size() == 2u);
    CHECK (packPlan.items[0].theme->glow == true);
}

TEST_CASE ("UI-06: Detached window & third-party host frame safe refresh and safe close during broadcast",
           "[themeManager][ui06]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();
    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    struct ThirdPartyInnerComponent final : juce::Component
    {
        int forcedPaints = 0;
        void paint (juce::Graphics&) override { ++forcedPaints; }
    };

    struct DetachedHostFrame final : juce::Component, ThemeManager::Listener
    {
        ThemeManager& manager;
        ThirdPartyInnerComponent innerVendorView;
        int frameRefreshes = 0;
        bool closeSelfOnNextRefresh = false;
        std::function<void()> onRequestSelfDestroy;

        explicit DetachedHostFrame (ThemeManager& m) : manager (m)
        {
            setSize (400, 300);
            innerVendorView.setBounds (0, 28, 400, 272);
            addAndMakeVisible (innerVendorView);
            manager.addListener (this);
        }

        ~DetachedHostFrame() override
        {
            manager.removeListener (this);
        }

        void themeChanged (const ThemeManager::CatalogSnapshot&) override
        {
            ++frameRefreshes;
            // Host frame repaints ONLY its own top header strip; never forces third-party child paint.
            repaint (0, 0, getWidth(), 28);
            if (closeSelfOnNextRefresh && onRequestSelfDestroy)
                onRequestSelfDestroy();
        }
    };

    auto frameA = std::make_unique<DetachedHostFrame> (mgr);
    auto frameB = std::make_unique<DetachedHostFrame> (mgr);

    // Frame A closes itself mid-broadcast while Frame B remains alive
    frameA->closeSelfOnNextRefresh = true;
    frameA->onRequestSelfDestroy = [&] { frameA.reset(); };

    int broadcastCalls = 0;
    mgr.onBroadcastLookChange = [&] { ++broadcastCalls; };

    REQUIRE (mgr.applyConfirmedLook ("porcelain").ok);
    CHECK (frameA == nullptr);
    REQUIRE (frameB != nullptr);
    CHECK (frameB->frameRefreshes == 1);
    CHECK (frameB->innerVendorView.forcedPaints == 0);
    CHECK (broadcastCalls >= 1);

    // Subsequent switch after frameA destruction must not hit any dangling callback
    REQUIRE (mgr.applyConfirmedLook ("high-contrast").ok);
    CHECK (frameB->frameRefreshes == 2);
    CHECK (frameB->innerVendorView.forcedPaints == 0);
}

TEST_CASE ("TM-11: Clean-profile external live reload, cross-profile portable exchange, and upgrade survival without restart",
           "[themeManager][tm11]")
{
    const juce::ScopedJuceInitialiser_GUI juce;

    // Profile A & Profile B are strictly isolated temp roots (zero %APPDATA% writes).
    IsolatedEnv profileA;
    IsolatedEnv profileB;
    const auto exchangeFile = profileA.root.getChildFile ("cross-profile-midnight-mint.mrtheme.json");

    std::string droppedId;
    std::string profileBImportedId;

    // 1. Profile A clean start -> externally drop valid .mrtheme.json -> live pollWatchedDirectory(true) without restart
    {
        auto settingsA = profileA.openSettings();
        settingsA->setValue ("userPrefA", "keep-profile-a");
        settingsA->saveIfNeeded();

        ThemeManager mgrA (profileA.themesDir, settingsA.get());
        mgrA.initialize();
        REQUIRE (countEntriesWithOrigin (mgrA.snapshot(), ThemeManager::Origin::builtIn) == 14);
        REQUIRE (countEntriesWithOrigin (mgrA.snapshot(), ThemeManager::Origin::user) == 0);

        auto droppedDoc = makeValidUserTheme ("Midnight Mint Live Drop", 0xFF62E2C3u, "Clean Profile Tester", { "dark", "mint", "tm11" });
        droppedDoc.colours["playhead"] = 0xFFB7F6E6u;
        droppedId = droppedDoc.id;

        // Externally drop the JSON file into Profile A's managed User/ directory while mgrA is running
        const auto dropFile = mgrA.userThemesDir().getChildFile (juce::String (droppedId) + ".mrtheme.json");
        REQUIRE (dropFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (droppedDoc).c_str())));

        // Live reload WITHOUT restarting ThemeManager
        mgrA.pollWatchedDirectory (true);
        const auto liveEntry = mgrA.findEntry (droppedId);
        REQUIRE (liveEntry.has_value());
        CHECK (liveEntry->status == ThemeManager::EntryStatus::ok);
        CHECK (liveEntry->theme.name == "Midnight Mint Live Drop");
        CHECK (liveEntry->theme.colours.at ("accent") == 0xFF62E2C3u);
        CHECK (liveEntry->theme.colours.at ("accentSoft") == 0x3362E2C3u);

        // Apply live-dropped Look in Profile A and export a portable copy
        REQUIRE (mgrA.applyConfirmedLook (droppedId).ok);
        CHECK (mgrA.snapshot().activeId == droppedId);
        CHECK (ui::colour::accent == juce::Colour (0xFF62E2C3u));

        const auto expRes = mgrA.exportSingleTheme (droppedId, exchangeFile);
        REQUIRE (expRes.ok);
        REQUIRE (exchangeFile.existsAsFile());
        const auto exportedText = exchangeFile.loadFileAsString().toStdString();
        CHECK (exportedText.find ("\"accentSoft\": \"#62E2C333\"") != std::string::npos);
        CHECK (exportedText.find ("app.settings") == std::string::npos);
    }

    // 2. Profile B clean start -> import portable copy from Profile A -> apply
    {
        auto settingsB = profileB.openSettings();
        settingsB->setValue ("userPrefB", "keep-profile-b");
        settingsB->saveIfNeeded();

        ThemeManager mgrB (profileB.themesDir, settingsB.get());
        mgrB.initialize();
        REQUIRE (countEntriesWithOrigin (mgrB.snapshot(), ThemeManager::Origin::builtIn) == 14);
        REQUIRE (countEntriesWithOrigin (mgrB.snapshot(), ThemeManager::Origin::imported) == 0);

        auto plan = mgrB.analyzeImportFile (exchangeFile);
        REQUIRE (plan.hasAnyValid());
        REQUIRE_FALSE (plan.hasAnyErrors());
        REQUIRE (plan.items.size() == 1u);
        CHECK (plan.items[0].action == ThemeManager::ImportPlanItem::Action::importNew);

        const auto commitRes = mgrB.commitImportPlan (plan);
        REQUIRE (commitRes.ok);
        REQUIRE (countEntriesWithOrigin (mgrB.snapshot(), ThemeManager::Origin::imported) == 1);

        // Resolve imported Look by stable ID and apply in Profile B
        for (const auto& e : mgrB.snapshot().entries)
            if (e.origin == ThemeManager::Origin::imported)
                profileBImportedId = e.id;
        REQUIRE_FALSE (profileBImportedId.empty());
        CHECK (isUserThemeId (profileBImportedId));

        REQUIRE (mgrB.applyConfirmedLook (profileBImportedId).ok);
        CHECK (mgrB.snapshot().activeId == profileBImportedId);
        CHECK (ui::colour::accent == juce::Colour (0xFF62E2C3u));
        CHECK (ui::colour::accentSoft == juce::Colour (0x3362E2C3u));
    }

    // 3. Simulate upgrade: fresh ThemeManager re-init over existing Profile A & Profile B dirs
    {
        auto settingsA2 = profileA.openSettings();
        ThemeManager upgradedA (profileA.themesDir, settingsA2.get());
        upgradedA.initialize();
        const auto snapA = upgradedA.snapshot();
        CHECK (countEntriesWithOrigin (snapA, ThemeManager::Origin::builtIn) == 14);
        CHECK (countEntriesWithOrigin (snapA, ThemeManager::Origin::user) == 1);
        CHECK (snapA.activeId == droppedId);
        CHECK_FALSE (snapA.fallbackActive);
        CHECK (settingsA2->getValue ("userPrefA") == "keep-profile-a");
        const auto entryA = upgradedA.findEntry (droppedId);
        REQUIRE (entryA.has_value());
        CHECK (entryA->theme.name == "Midnight Mint Live Drop");
        CHECK (entryA->theme.colours.at ("accentSoft") == 0x3362E2C3u);
    }

    {
        auto settingsB2 = profileB.openSettings();
        ThemeManager upgradedB (profileB.themesDir, settingsB2.get());
        upgradedB.initialize();
        const auto snapB = upgradedB.snapshot();
        CHECK (countEntriesWithOrigin (snapB, ThemeManager::Origin::builtIn) == 14);
        CHECK (countEntriesWithOrigin (snapB, ThemeManager::Origin::imported) == 1);
        CHECK (snapB.activeId == profileBImportedId);
        CHECK_FALSE (snapB.fallbackActive);
        CHECK (settingsB2->getValue ("userPrefB") == "keep-profile-b");
        const auto entryB = upgradedB.findEntry (profileBImportedId);
        REQUIRE (entryB.has_value());
        CHECK (entryB->theme.name == "Midnight Mint Live Drop");
        CHECK (entryB->theme.colours.at ("accent") == 0xFF62E2C3u);
    }

    ui::applyLook ("studio-night");
}

TEST_CASE ("ADR-0196 Section 5 #4: Failed-pack default-skip, explicit valid-subset transaction, Replace confirmation, and legacy zero-overwrite",
           "[themeManager][importReview][adr0196]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();
    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    // Build a 3-entry pack: 2 valid user themes + 1 invalid entry (fails mandatory contrast)
    auto valid1 = makeValidUserTheme ("Valid Pack Look One", 0xFF62E2C3u, "Pack Author", { "pack", "one" });
    auto valid2 = makeValidUserTheme ("Valid Pack Look Two", 0xFFFF9A4Du, "Pack Author", { "pack", "two" });
    auto invalid3 = makeValidUserTheme ("Broken Contrast Look", 0xFF000000u, "Pack Author", { "broken" });
    invalid3.colours["text"] = 0xFF000000u;   // black on black -> fails WCAG contrast

    ThemePackDocument mixedPack;
    mixedPack.name = "Mixed Pack";
    mixedPack.description = "Two valid looks and one broken look";
    mixedPack.creator = "Pack Author";
    mixedPack.themes = { valid1, valid2, invalid3 };

    const auto packFile = env.root.getChildFile ("mixed-failed-pack.mrthemes.json");
    REQUIRE (packFile.replaceWithText (juce::String::fromUTF8 (serializeThemePackJson (mixedPack).c_str())));

    // 1. Analyze failed pack: ALL entries MUST default to Skip (zero writes!)
    auto rawPlan = mgr.analyzeImportFile (packFile);
    CHECK (rawPlan.isPack == true);
    CHECK (rawPlan.failedPackDefaultSkipped == true);
    CHECK (rawPlan.hasAnyValid());
    CHECK (rawPlan.hasAnyErrors());
    REQUIRE (rawPlan.items.size() == 3u);
    CHECK (rawPlan.items[0].conflict == ThemeManager::ImportPlanItem::ConflictKind::none);
    CHECK (rawPlan.items[0].action == ThemeManager::ImportPlanItem::Action::skip);
    CHECK (rawPlan.items[1].conflict == ThemeManager::ImportPlanItem::ConflictKind::none);
    CHECK (rawPlan.items[1].action == ThemeManager::ImportPlanItem::Action::skip);
    CHECK (rawPlan.items[2].conflict == ThemeManager::ImportPlanItem::ConflictKind::invalid);
    CHECK (rawPlan.items[2].action == ThemeManager::ImportPlanItem::Action::skip);

    // Committing default failed-pack plan writes ZERO files
    const auto noopRes = mgr.commitImportPlan (rawPlan);
    CHECK_FALSE (noopRes.ok);
    CHECK (countEntriesWithOrigin (mgr.snapshot(), ThemeManager::Origin::imported) == 0);
    CHECK_FALSE (mgr.findEntry (valid1.id).has_value());
    CHECK_FALSE (mgr.findEntry (valid2.id).has_value());

    // 2. Interactive ImportReviewDialog enforces safeguard until user explicitly clicks Select Valid Subset
    ImportReviewDialog dlg (rawPlan);
    dlg.setSize (ImportReviewDialog::defaultWidth, ImportReviewDialog::defaultHeight);
    CHECK (dlg.isFailedPackSafeguardActive());
    CHECK (dlg.selectedImportCount() == 0);
    CHECK_FALSE (dlg.canConfirmImport());

    // Invalid entry cannot be opted into importing
    CHECK_FALSE (dlg.setItemAction (2, ThemeManager::ImportPlanItem::Action::importNew, false));
    CHECK (dlg.currentPlan().items[2].action == ThemeManager::ImportPlanItem::Action::skip);

    // Explicit valid-subset selection activates ONLY the 2 valid entries
    const int selectedCount = dlg.selectValidSubset();
    CHECK (selectedCount == 2);
    CHECK (dlg.selectedImportCount() == 2);
    CHECK (dlg.canConfirmImport());
    CHECK (dlg.currentPlan().items[0].action == ThemeManager::ImportPlanItem::Action::importNew);
    CHECK (dlg.currentPlan().items[1].action == ThemeManager::ImportPlanItem::Action::importNew);
    CHECK (dlg.currentPlan().items[2].action == ThemeManager::ImportPlanItem::Action::skip);

    // Confirm callback delivers edited plan and commits ONLY the 2 valid entries cleanly
    ThemeManager::ImportPlan confirmedPlan;
    bool confirmed = false;
    dlg.onConfirm = [&] (ThemeManager::ImportPlan p) { confirmed = true; confirmedPlan = std::move (p); };
    dlg.confirmImport();
    REQUIRE (confirmed);

    const auto commitRes = mgr.commitImportPlan (confirmedPlan);
    REQUIRE (commitRes.ok);
    CHECK (countEntriesWithOrigin (mgr.snapshot(), ThemeManager::Origin::imported) == 2);
    CHECK (mgr.findEntry (valid1.id).has_value());
    CHECK (mgr.findEntry (valid2.id).has_value());
    CHECK_FALSE (mgr.findEntry (invalid3.id).has_value());

    // 3. Static prepareFailedPackSubset helper also preserves invalid skip and selects valid subset
    auto planHelper = rawPlan;
    CHECK (ThemeManager::prepareFailedPackSubset (planHelper) == 2);
    CHECK (planHelper.items[2].action == ThemeManager::ImportPlanItem::Action::skip);

    // 4. Existing user ID with changed content defaults to keepBothNewId; Replace requires explicit confirmation
    auto updatedValid1 = valid1;
    updatedValid1.name = "Valid Pack Look One (Edited)";
    updatedValid1.colours["accent"] = 0xFF3EE0FFu;
    updatedValid1.colours["accentSoft"] = 0x333EE0FFu;
    const auto conflictFile = env.root.getChildFile ("conflict-valid1.mrtheme.json");
    REQUIRE (conflictFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (updatedValid1).c_str())));

    auto conflictPlan = mgr.analyzeImportFile (conflictFile);
    REQUIRE (conflictPlan.items.size() == 1u);
    CHECK (conflictPlan.items[0].conflict == ThemeManager::ImportPlanItem::ConflictKind::sameIdChangedContent);
    CHECK (conflictPlan.items[0].action == ThemeManager::ImportPlanItem::Action::keepBothNewId);

    ImportReviewDialog conflictDlg (conflictPlan);
    CHECK (conflictDlg.canConfirmImport());
    // Selecting replaceExisting WITHOUT confirmReplace blocks confirmation!
    REQUIRE (conflictDlg.setItemAction (0, ThemeManager::ImportPlanItem::Action::replaceExisting, false));
    CHECK (conflictDlg.hasUnconfirmedReplace());
    CHECK_FALSE (conflictDlg.canConfirmImport());
    // With explicit confirmReplace=true, Replace is allowed and commits cleanly
    REQUIRE (conflictDlg.setItemAction (0, ThemeManager::ImportPlanItem::Action::replaceExisting, true));
    CHECK_FALSE (conflictDlg.hasUnconfirmedReplace());
    CHECK (conflictDlg.canConfirmImport());
    REQUIRE (mgr.commitImportPlan (conflictDlg.currentPlan()).ok);
    REQUIRE (mgr.findEntry (valid1.id).has_value());
    CHECK (mgr.findEntry (valid1.id)->theme.name == "Valid Pack Look One (Edited)");

    // 5. LooksView::applyImportReviewDecision rejects invalid actions on invalid rows & confirms replace flag
    auto helperPlan = conflictPlan;
    CHECK (LooksView::applyImportReviewDecision (helperPlan, 0, ThemeManager::ImportPlanItem::Action::replaceExisting, true));
    CHECK (helperPlan.items[0].replaceConfirmed == true);
    CHECK_FALSE (LooksView::applyImportReviewDecision (rawPlan, 2, ThemeManager::ImportPlanItem::Action::importNew, false));

    // 6. Legacy reference file matching built-in factory Looks defaults to identicalToFactory + Skip (zero factory overwrites)
    const auto factories = ui::factoryThemeDocuments();
    std::ostringstream legacyJson;
    legacyJson << "{\"format\":\"Mr Music Studio built-in Looks reference\",\"looks\":[";
    for (size_t i = 0; i < 10u; ++i)
    {
        const auto& f = factories[i];
        if (i > 0) legacyJson << ",";
        legacyJson << "{\"id\":\"" << f.id << "\",\"name\":\"" << f.name
                   << "\",\"mood\":\"" << f.description
                   << "\",\"dark\":" << (f.dark ? "true" : "false")
                   << ",\"editorialHeadings\":" << (f.editorialHeadings ? "true" : "false")
                   << ",\"radius\":" << static_cast<int> (f.radius)
                   << ",\"radiusSmall\":" << static_cast<int> (f.radiusSmall)
                   << ",\"colours\":{";
        const auto& toks = canonicalTokenNames();
        for (size_t t = 0; t < toks.size(); ++t)
        {
            if (t > 0) legacyJson << ",";
            const bool alpha = (std::string_view (toks[t]) == "accentSoft");
            legacyJson << "\"" << toks[t] << "\":\"" << formatFileHex (f.colours.at (toks[t]), alpha) << "\"";
        }
        legacyJson << "}}";
    }
    legacyJson << "]}";

    const auto legacyFile = env.root.getChildFile ("legacy-10-looks.json");
    REQUIRE (legacyFile.replaceWithText (juce::String::fromUTF8 (legacyJson.str().c_str())));
    const auto legacyPlan = mgr.analyzeImportFile (legacyFile);
    CHECK (legacyPlan.isLegacyReference == true);
    REQUIRE (legacyPlan.items.size() == 10u);
    for (size_t i = 0; i < 10u; ++i)
    {
        CHECK (legacyPlan.items[i].conflict == ThemeManager::ImportPlanItem::ConflictKind::identicalToFactory);
        CHECK (legacyPlan.items[i].action == ThemeManager::ImportPlanItem::Action::skip);
        if (factories[i].id == "afterglow")
        {
            CHECK (legacyPlan.items[i].glowRestored == true);
            CHECK (legacyPlan.items[i].theme->glow == true);
        }
    }
    CHECK (countEntriesWithOrigin (mgr.snapshot(), ThemeManager::Origin::builtIn) == 14);
}

TEST_CASE ("ADR-0196 Section 6 Live Updates: Dirty-draft external-edit conflict bar (Compare, Reload, Save Local As New, Keep Local)",
           "[themeManager][looksView][conflict][adr0196]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();
    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    auto activeDoc = makeValidUserTheme ("Studio Live Edit", 0xFF62E2C3u, "Original Author", { "live" });
    REQUIRE (mgr.saveUserTheme (activeDoc, {}, true).ok);
    const std::string activeId = activeDoc.id;

    LooksView view (&mgr, settings.get());
    view.setSize (LooksView::width, LooksView::height);
    view.refresh();

    // Open active Look in draft editor and dirty it locally
    view.beginEditingLook (activeId);
    CHECK_FALSE (view.hasUnsavedDraft());
    CHECK_FALSE (view.hasExternalConflict());

    view.setDraft ("Local Unsaved Mint", "#0B1517 #FF8FB1");
    REQUIRE (view.hasUnsavedDraft());
    REQUIRE (view.currentDraft().id == activeId);
    const auto localDraftName = view.currentDraft().name;
    const auto localDraftAccent = view.currentDraft().colours.at ("accent");

    // 1. External edit on disk while draft is dirty -> triggers conflict bar without overwriting EITHER version
    const auto activeFile = mgr.findEntry (activeId)->file;
    auto extV1 = mgr.findEntry (activeId)->theme;
    extV1.name = "External Disk V1";
    extV1.colours["accent"] = 0xFFFF9A4Du;
    extV1.colours["accentSoft"] = 0x33FF9A4Du;
    REQUIRE (activeFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (extV1).c_str())));

    mgr.pollWatchedDirectory (true);
    REQUIRE (view.hasExternalConflict());
    REQUIRE (view.pendingExternalTheme().has_value());
    // Neither local draft nor external file was overwritten!
    CHECK (view.currentDraft().name == localDraftName);
    CHECK (view.currentDraft().colours.at ("accent") == localDraftAccent);
    CHECK (view.pendingExternalTheme()->name == "External Disk V1");
    CHECK (view.pendingExternalTheme()->colours.at ("accent") == 0xFFFF9A4Du);

    // Action A: Compare -> returns explicit field diffs without mutating draft or disk
    const auto diffs = view.compareExternalConflictDiff();
    CHECK_FALSE (diffs.empty());
    bool mentionsNameOrAccent = false;
    for (const auto& d : diffs)
        if (d.find ("name") != std::string::npos || d.find ("accent") != std::string::npos)
            mentionsNameOrAccent = true;
    CHECK (mentionsNameOrAccent);
    CHECK (view.hasExternalConflict());
    CHECK (view.currentDraft().name == localDraftName);

    // Action B: Reload External -> loads disk version into draft and clears conflict bar
    REQUIRE (view.resolveExternalConflictReload());
    CHECK_FALSE (view.hasExternalConflict());
    CHECK (view.currentDraft().name == "External Disk V1");
    CHECK (view.currentDraft().colours.at ("accent") == 0xFFFF9A4Du);

    // 2. Dirty draft again, trigger External Disk V2 -> test Action C: Save Local As New
    view.setDraft ("Local Fork Draft", "#16101A #FF8FB1");
    REQUIRE (view.hasUnsavedDraft());

    auto extV2 = extV1;
    extV2.name = "External Disk V2";
    extV2.colours["accent"] = 0xFF3EE0FFu;
    extV2.colours["accentSoft"] = 0x333EE0FFu;
    REQUIRE (activeFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (extV2).c_str())));

    mgr.pollWatchedDirectory (true);
    REQUIRE (view.hasExternalConflict());

    const auto saveAsRes = view.resolveExternalConflictSaveLocalAsNew();
    REQUIRE (saveAsRes.ok);
    CHECK (isUserThemeId (saveAsRes.id));
    CHECK (saveAsRes.id != activeId);
    CHECK_FALSE (view.hasExternalConflict());

    // Both the external disk file (activeId) AND the newly saved local copy (saveAsRes.id) exist intact!
    const auto savedFork = mgr.findEntry (saveAsRes.id);
    REQUIRE (savedFork.has_value());
    CHECK (savedFork->theme.name == "Local Fork Draft");
    const auto diskParsed = parseThemeJson (activeFile.loadFileAsString().toStdString(), "disk.mrtheme.json");
    REQUIRE (diskParsed.okWithContrast());
    CHECK (diskParsed.theme->name == "External Disk V2");

    // 3. Re-edit activeId, dirty it, trigger External Disk V3 -> test Action D: Keep Local + hash suppression
    view.beginEditingLook (activeId);
    view.setDraft ("Local Kept Draft", "#0B1517 #5FE3C0");
    REQUIRE (view.hasUnsavedDraft());

    auto extV3 = extV2;
    extV3.name = "External Disk V3";
    extV3.colours["accent"] = 0xFFFFD400u;
    extV3.colours["accentSoft"] = 0x33FFD400u;
    REQUIRE (activeFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (extV3).c_str())));

    mgr.pollWatchedDirectory (true);
    REQUIRE (view.hasExternalConflict());
    REQUIRE (view.resolveExternalConflictKeepLocal());
    CHECK_FALSE (view.hasExternalConflict());
    CHECK (view.hasUnsavedDraft());
    CHECK (view.currentDraft().name == "Local Kept Draft");

    // Polling again with the SAME external file hash MUST NOT re-trigger the conflict bar
    mgr.pollWatchedDirectory (true);
    CHECK_FALSE (view.hasExternalConflict());

    ui::applyLook ("studio-night");
}

TEST_CASE ("TM-06 / ADR-0196 Section 5 #4: On-disk multi-file import recovery journal crash replay on initialize()",
           "[themeManager][tm06][journal][adr0196]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;

    std::string existingId;
    std::string existingOriginalJson;
    std::string partialNewId;

    // 1. Create a valid existing user Look, then simulate a mid-batch crash during multi-file import commit
    {
        auto settings = env.openSettings();
        ThemeManager mgr (env.themesDir, settings.get());
        mgr.initialize();

        auto existingDoc = makeValidUserTheme ("Original User Look", 0xFF62E2C3u, "Original Owner", { "orig" });
        REQUIRE (mgr.saveUserTheme (existingDoc, {}, true).ok);
        existingId = existingDoc.id;

        const auto existingFile = mgr.findEntry (existingId)->file;
        REQUIRE (existingFile.existsAsFile());
        existingOriginalJson = existingFile.loadFileAsString().toStdString();

        // Back up original file into Themes/Backups/<id>.import-bak.mrtheme.json (as commitImportPlan does)
        const auto backupFile = mgr.backupsDir().getChildFile (juce::String::fromUTF8 (existingId.c_str()) + ".import-bak.mrtheme.json");
        REQUIRE (existingFile.copyFileTo (backupFile));

        // Simulate partially overwritten existing file on disk
        auto halfReplaced = existingDoc;
        halfReplaced.name = "Corrupted Partial Overwrite";
        halfReplaced.colours["accent"] = 0xFFFF5A5Fu;
        halfReplaced.colours["accentSoft"] = 0x33FF5A5Fu;
        REQUIRE (existingFile.replaceWithText (juce::String::fromUTF8 (serializeThemeJson (halfReplaced).c_str())));

        // Simulate a partially committed new file + stray staged file left behind by a crash
        auto partialNewDoc = makeValidUserTheme ("Partial Uncommitted Look", 0xFFFF9A4Du, "Crash Batch", { "partial" });
        partialNewId = partialNewDoc.id;
        const auto partialTarget = mgr.userThemesDir().getChildFile (juce::String::fromUTF8 (partialNewId.c_str()) + ".mrtheme.json");
        const auto strayStaged = mgr.stagingDir().getChildFile (juce::String::fromUTF8 (partialNewId.c_str()) + ".staged.mrtheme.json");
        const auto partialJson = serializeThemeJson (partialNewDoc);
        REQUIRE (partialTarget.replaceWithText (juce::String::fromUTF8 (partialJson.c_str())));
        REQUIRE (strayStaged.replaceWithText (juce::String::fromUTF8 (partialJson.c_str())));

        // Plant realistic Themes/Staging/import-journal.json matching commitImportPlan() format
        auto rootObj = std::make_unique<juce::DynamicObject>();
        rootObj->setProperty ("format", "mr-music-studio.import-journal");
        rootObj->setProperty ("schemaVersion", 1);
        juce::Array<juce::var> jEntries;
        {
            auto e1 = std::make_unique<juce::DynamicObject>();
            e1->setProperty ("id", juce::String::fromUTF8 (existingId.c_str()));
            e1->setProperty ("stagedPath", mgr.stagingDir().getChildFile (juce::String::fromUTF8 (existingId.c_str()) + ".staged.mrtheme.json").getFullPathName());
            e1->setProperty ("targetPath", existingFile.getFullPathName());
            e1->setProperty ("backupPath", backupFile.getFullPathName());
            e1->setProperty ("hadExisting", true);
            jEntries.add (juce::var (e1.release()));
        }
        {
            auto e2 = std::make_unique<juce::DynamicObject>();
            e2->setProperty ("id", juce::String::fromUTF8 (partialNewId.c_str()));
            e2->setProperty ("stagedPath", strayStaged.getFullPathName());
            e2->setProperty ("targetPath", partialTarget.getFullPathName());
            e2->setProperty ("backupPath", juce::String());
            e2->setProperty ("hadExisting", false);
            jEntries.add (juce::var (e2.release()));
        }
        rootObj->setProperty ("entries", jEntries);
        const auto journalJson = juce::JSON::toString (juce::var (rootObj.release()), false);
        REQUIRE (mgr.importJournalFile().replaceWithText (journalJson));
        REQUIRE (mgr.importJournalFile().existsAsFile());
    }

    // 2. Restart ThemeManager::initialize() -> automatically replays recoverInterruptedImportJournal()
    {
        auto settings = env.openSettings();
        ThemeManager recovered (env.themesDir, settings.get());
        recovered.initialize();

        // Journal cleared, stray staged file deleted, partially committed new file removed!
        CHECK_FALSE (recovered.importJournalFile().existsAsFile());
        CHECK_FALSE (recovered.userThemesDir().getChildFile (juce::String::fromUTF8 (partialNewId.c_str()) + ".mrtheme.json").existsAsFile());
        CHECK_FALSE (recovered.stagingDir().getChildFile (juce::String::fromUTF8 (partialNewId.c_str()) + ".staged.mrtheme.json").existsAsFile());
        CHECK_FALSE (recovered.findEntry (partialNewId).has_value());

        // Original user Look is restored verbatim on disk and in the catalog!
        const auto restoredEntry = recovered.findEntry (existingId);
        REQUIRE (restoredEntry.has_value());
        CHECK (restoredEntry->status == ThemeManager::EntryStatus::ok);
        CHECK (restoredEntry->theme.name == "Original User Look");
        CHECK (restoredEntry->theme.colours.at ("accent") == 0xFF62E2C3u);
        CHECK (restoredEntry->file.loadFileAsString().toStdString() == existingOriginalJson);

        // Active selection preserved cleanly with recovery note recorded and zero corrupt entries
        const auto snap = recovered.snapshot();
        CHECK (snap.activeId == existingId);
        CHECK_FALSE (snap.fallbackActive);
        CHECK (snap.lastError.containsIgnoreCase ("Recovered"));
        CHECK (countEntriesWithOrigin (snap, ThemeManager::Origin::builtIn) == 14);
        CHECK (countEntriesWithOrigin (snap, ThemeManager::Origin::user) == 1);

        // Idempotent: calling recoverInterruptedImportJournal() again returns false
        CHECK_FALSE (recovered.recoverInterruptedImportJournal());
    }

    ui::applyLook ("studio-night");
}

TEST_CASE ("Appearance Make Your Own Gorgeous Coffee and TokenRow in-place editing never hang or crash", "[themeManager][looksView][regression]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    IsolatedEnv env;
    auto settings = env.openSettings();
    ThemeManager mgr (env.themesDir, settings.get());
    mgr.initialize();

    LooksView view (&mgr, settings.get());
    view.setSize (1040, 960);

    // 1. Exact user repro: Gorgeous Coffee (#323530 #f7cac9 #edb490 #ebb480 #6e8770)
    // Must terminate immediately, pass all 24 WCAG checks, and Save & Apply cleanly!
    view.setDraft ("Gorgeous Coffee", "#323530 #f7cac9 #edb490 #ebb480 #6e8770");
    CHECK (view.hasUnsavedDraft());
    REQUIRE (view.saveCurrentDraft (true));
    CHECK_FALSE (view.hasUnsavedDraft());

    const auto snap = mgr.snapshot();
    const auto active = mgr.findEntry (snap.activeId);
    REQUIRE (active.has_value());
    CHECK (active->theme.name == "Gorgeous Coffee");
    CHECK (active->status == ThemeManager::EntryStatus::ok);
    CHECK (active->contrast.passes());
    CHECK (ui::currentLook().name == "Gorgeous Coffee");

    // 2. Raw mixed-polarity ThemeDocument also repairs cleanly via buildRepairPreview()
    {
        auto rawBroken = active->theme;
        rawBroken.colours["canvas"] = 0xFF323530u;
        rawBroken.colours["panel"] = 0xFFF7CAC9u;
        rawBroken.colours["control"] = 0xFFEDB490u;
        rawBroken.colours["text"] = 0xFFEBB480u;
        rawBroken.colours["accent"] = 0xFF6E8770u;
        const auto before = validateContrast (rawBroken.colours);
        CHECK_FALSE (before.passes());

        const auto repaired = buildRepairPreview (rawBroken);
        CHECK (repaired.report.passes());
        CHECK_FALSE (repaired.changes.empty());
    }

    // 3. TokenRow in-place commit & reset must NEVER destroy the active TokenRow mid-callback (ASan UAF guard)
    {
        std::vector<juce::TextEditor*> hexEditors;
        for (int i = 0; i < view.getNumChildComponents(); ++i)
        {
            auto* child = view.getChildComponent (i);
            for (int j = 0; j < child->getNumChildComponents(); ++j)
            {
                if (auto* te = dynamic_cast<juce::TextEditor*> (child->getChildComponent (j)))
                    hexEditors.push_back (te);
            }
        }
        REQUIRE (! hexEditors.empty());
        auto* firstRow = hexEditors.front()->getParentComponent();
        REQUIRE (firstRow != nullptr);
        CHECK (firstRow->getWidth() > 0);

        // Simulate typing a valid colour and pressing Enter -> triggers onCommit -> syncTokenRows()
        hexEditors.front()->setText ("#F2E8DF", false);
        if (hexEditors.front()->onReturnKey)
            hexEditors.front()->onReturnKey();

        // The same TokenRow instance must still be alive and positioned (updated in-place, not freed!)
        bool stillPresent = false;
        for (int i = 0; i < view.getNumChildComponents(); ++i)
            if (view.getChildComponent (i) == firstRow)
                stillPresent = true;
        CHECK (stillPresent);
        CHECK (firstRow->getWidth() > 0);
        CHECK (view.hasUnsavedDraft());

        // Trigger the TokenRow's Reset button -> triggers onReset -> syncTokenRows()
        for (int j = 0; j < firstRow->getNumChildComponents(); ++j)
        {
            if (auto* btn = dynamic_cast<juce::TextButton*> (firstRow->getChildComponent (j)))
            {
                btn->triggerClick();
                break;
            }
        }
        stillPresent = false;
        for (int i = 0; i < view.getNumChildComponents(); ++i)
            if (view.getChildComponent (i) == firstRow)
                stillPresent = true;
        CHECK (stillPresent);
    }

    ui::applyLook ("studio-night");
}
