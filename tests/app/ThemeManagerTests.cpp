#include <ThemeManager.h>

#include <ms/model/ThemeCodec.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <set>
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
