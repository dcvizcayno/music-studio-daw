#include "ThemeManager.h"

#include "SetupSettings.h"

#include <ms/model/Palette.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>

namespace ms::app
{
    namespace th = model::theme;
    namespace pal = model::palette;

    namespace
    {
        ThemeManager*& globalPtr() noexcept
        {
            static ThemeManager* ptr = nullptr;
            return ptr;
        }

        std::atomic<std::uint64_t> gTempCounter { 1 };

        std::string readFileUtf8 (const juce::File& file, std::size_t maxBytes, bool& tooLarge)
        {
            tooLarge = false;
            if (! file.existsAsFile())
                return {};
            const auto sz = file.getSize();
            if (sz < 0 || static_cast<std::size_t> (sz) > maxBytes)
            {
                tooLarge = true;
                return {};
            }
            juce::MemoryBlock mb;
            if (! file.loadFileAsData (mb))
                return {};
            return std::string (static_cast<const char*> (mb.getData()), mb.getSize());
        }

        std::string formatFirstErrors (const std::vector<th::FieldError>& errors)
        {
            if (errors.empty())
                return {};
            std::string s;
            const std::size_t n = std::min<std::size_t> (errors.size(), 3u);
            for (std::size_t i = 0; i < n; ++i)
            {
                if (i > 0) s += " | ";
                if (! errors[i].field.empty())
                    s += errors[i].field + ": ";
                s += errors[i].message;
            }
            if (errors.size() > n)
                s += " (+" + std::to_string (errors.size() - n) + " more)";
            return s;
        }

        std::string summarizeTokenDiff (const th::ThemeDocument& a, const th::ThemeDocument& b)
        {
            std::vector<std::string> diffs;
            if (a.name != b.name) diffs.push_back ("name");
            if (a.dark != b.dark) diffs.push_back ("dark");
            if (a.editorialHeadings != b.editorialHeadings) diffs.push_back ("editorialHeadings");
            if (a.glow != b.glow) diffs.push_back ("glow");
            if (std::abs (a.radius - b.radius) > 1e-6) diffs.push_back ("radius");
            if (std::abs (a.radiusSmall - b.radiusSmall) > 1e-6) diffs.push_back ("radiusSmall");
            int colourDiffs = 0;
            for (const char* tok : th::canonicalTokenNames())
            {
                const auto ia = a.colours.find (tok);
                const auto ib = b.colours.find (tok);
                if (ia != a.colours.end() && ib != b.colours.end() && ia->second != ib->second)
                    ++colourDiffs;
            }
            if (colourDiffs > 0)
                diffs.push_back (std::to_string (colourDiffs) + " colour(s)");
            if (diffs.empty())
                return "Identical visual values";
            std::string out = "Changed: ";
            for (std::size_t i = 0; i < diffs.size(); ++i)
            {
                if (i > 0) out += ", ";
                out += diffs[i];
            }
            return out;
        }

        std::string deterministicLegacyMigrationId (const std::string& fingerprint)
        {
            return th::deterministicFactoryCopyId ("legacy-custom-" + fingerprint);
        }

        std::string makeFileStamp (const juce::File& file, bool tooLarge, const std::string& contentHash)
        {
            const auto mtime = file.getLastModificationTime().toMilliseconds();
            const auto size = file.getSize();
            return std::to_string (static_cast<long long> (mtime)) + ":"
                 + std::to_string (static_cast<long long> (size)) + ":"
                 + (tooLarge ? std::string ("oversize") : contentHash);
        }
    }

    // ---------------------------------------------------------------------- ImportPlan helpers
    bool ThemeManager::ImportPlan::hasAnyValid() const noexcept
    {
        return std::any_of (items.begin(), items.end(),
                            [] (const ImportPlanItem& i) { return i.theme.has_value() && i.errors.empty() && i.contrast.passes(); });
    }

    bool ThemeManager::ImportPlan::hasAnyErrors() const noexcept
    {
        if (! topLevelErrors.empty())
            return true;
        return std::any_of (items.begin(), items.end(),
                            [] (const ImportPlanItem& i) { return ! i.errors.empty() || ! i.contrast.passes(); });
    }

    // ---------------------------------------------------------------------- lifecycle
    ThemeManager::ThemeManager (juce::File root, juce::PropertiesFile* settings)
        : rootDir (root != juce::File() ? std::move (root) : setup::themesRootFolder()),
          appSettings (settings)
    {
        state.themesRoot = rootDir;
    }

    ThemeManager::~ThemeManager()
    {
        stopTimer();
        if (globalPtr() == this)
            globalPtr() = nullptr;
    }

    ThemeManager* ThemeManager::globalInstance() noexcept { return globalPtr(); }
    void ThemeManager::setGlobalInstance (ThemeManager* instance) noexcept { globalPtr() = instance; }

    void ThemeManager::addListener (Listener* l) { listeners.add (l); }
    void ThemeManager::removeListener (Listener* l) { listeners.remove (l); }

    bool ThemeManager::isContainedInManagedDir (const juce::File& target, const juce::File& managedDir)
    {
        if (target == juce::File() || managedDir == juce::File())
            return false;
        if (target.isSymbolicLink())
            return false;
        std::error_code ec;
       #if JUCE_WINDOWS
        const auto canonRoot = std::filesystem::weakly_canonical (std::filesystem::path (managedDir.getFullPathName().toWideCharPointer()), ec);
       #else
        const auto canonRoot = std::filesystem::weakly_canonical (std::filesystem::path (managedDir.getFullPathName().toRawUTF8()), ec);
       #endif
        if (ec)
            return false;
       #if JUCE_WINDOWS
        const auto canonTarget = std::filesystem::weakly_canonical (std::filesystem::path (target.getFullPathName().toWideCharPointer()), ec);
       #else
        const auto canonTarget = std::filesystem::weakly_canonical (std::filesystem::path (target.getFullPathName().toRawUTF8()), ec);
       #endif
        if (ec)
            return false;
        auto rootIt = canonRoot.begin();
        auto tgtIt = canonTarget.begin();
        for (; rootIt != canonRoot.end(); ++rootIt, ++tgtIt)
        {
            if (tgtIt == canonTarget.end() || *rootIt != *tgtIt)
                return false;
        }
        return true;
    }

    void ThemeManager::ensureDirectories()
    {
        rootDir.createDirectory();
        userThemesDir().createDirectory();
        backupsDir().createDirectory();
        trashDir().createDirectory();
        stagingDir().createDirectory();
    }

    void ThemeManager::loadIndex()
    {
        index = {};
        const auto file = indexFile();
        if (! file.existsAsFile())
            return;
        const auto text = file.loadFileAsString();
        const auto parsed = juce::JSON::parse (text);
        if (! parsed.isObject())
        {
            // Corrupt index: rebuild cleanly from User/*.mrtheme.json without losing palettes.
            state.lastError = "Rebuilt theme index after detecting a damaged index.json.";
            return;
        }
        auto* obj = parsed.getDynamicObject();
        if (obj == nullptr)
            return;
        if (const auto* favs = obj->getProperty ("favorites").getArray())
            for (const auto& v : *favs)
                if (v.isString())
                    index.favorites.insert (v.toString().toStdString());
        if (auto* originsObj = obj->getProperty ("origins").getDynamicObject())
        {
            for (const auto& kv : originsObj->getProperties())
            {
                const auto s = kv.value.toString();
                index.origins[kv.name.toString().toStdString()] = (s == "imported") ? Origin::imported : Origin::user;
            }
        }
        if (auto* migObj = obj->getProperty ("legacyMigrations").getDynamicObject())
        {
            for (const auto& kv : migObj->getProperties())
                if (kv.value.isString())
                    index.legacyMigrations[kv.name.toString().toStdString()] = kv.value.toString().toStdString();
        }
        if (const auto* sup = obj->getProperty ("suppressedExternalHashes").getArray())
            for (const auto& v : *sup)
                if (v.isString())
                    index.suppressedExternalHashes.insert (v.toString().toStdString());
        index.publishGeneration = static_cast<std::int64_t> (static_cast<juce::int64> (obj->getProperty ("publishGeneration")));
    }

    bool ThemeManager::saveIndex() const
    {
        auto root = std::make_unique<juce::DynamicObject>();
        root->setProperty ("format", "mr-music-studio.theme-index");
        root->setProperty ("schemaVersion", 1);

        juce::Array<juce::var> favs;
        for (const auto& id : index.favorites)
            favs.add (juce::String::fromUTF8 (id.c_str()));
        root->setProperty ("favorites", favs);

        auto origins = std::make_unique<juce::DynamicObject>();
        for (const auto& [id, orig] : index.origins)
            origins->setProperty (juce::Identifier (juce::String::fromUTF8 (id.c_str())),
                                  orig == Origin::imported ? "imported" : "user");
        root->setProperty ("origins", juce::var (origins.release()));

        auto migs = std::make_unique<juce::DynamicObject>();
        for (const auto& [fp, id] : index.legacyMigrations)
            migs->setProperty (juce::Identifier (juce::String::fromUTF8 (fp.c_str())),
                               juce::String::fromUTF8 (id.c_str()));
        root->setProperty ("legacyMigrations", juce::var (migs.release()));

        juce::Array<juce::var> sup;
        for (const auto& h : index.suppressedExternalHashes)
            sup.add (juce::String::fromUTF8 (h.c_str()));
        root->setProperty ("suppressedExternalHashes", sup);

        root->setProperty ("publishGeneration", static_cast<juce::int64> (index.publishGeneration));

        const auto json = juce::JSON::toString (juce::var (root.release()), false).toStdString();
        juce::String err;
        return atomicWriteVerified (indexFile(), json, [] (const std::string& content) {
            return juce::JSON::parse (juce::String::fromUTF8 (content.c_str())).isObject();
        }, err);
    }

    bool ThemeManager::atomicWriteVerified (const juce::File& target,
                                            const std::string& utf8,
                                            const std::function<bool (const std::string&)>& verifier,
                                            juce::String& errorOut) const
    {
        const auto parent = target.getParentDirectory();
        if (! parent.exists() && ! parent.createDirectory())
        {
            errorOut = "Could not create folder: " + parent.getFullPathName();
            return false;
        }
        const auto seq = gTempCounter.fetch_add (1, std::memory_order_relaxed);
        const auto tmp = parent.getChildFile (target.getFileName() + ".tmp." + juce::String (static_cast<juce::int64> (seq)));
        {
            juce::FileOutputStream out (tmp);
            if (! out.openedOk())
            {
                errorOut = "Could not open temporary file for writing (folder may be read-only or full).";
                return false;
            }
            if (! out.write (utf8.data(), utf8.size()))
            {
                errorOut = "Write failed (disk may be full or read-only).";
                out.flush();
                tmp.deleteFile();
                return false;
            }
            out.flush();
        }
        // Reread and verify before replacing target
        bool tooLarge = false;
        const auto reread = readFileUtf8 (tmp, th::kMaxPackBytes, tooLarge);
        if (tooLarge || reread != utf8 || (verifier && ! verifier (reread)))
        {
            tmp.deleteFile();
            errorOut = "Verification reread failed after writing temporary file.";
            return false;
        }
        if (! tmp.moveFileTo (target))
        {
            tmp.deleteFile();
            errorOut = "Could not atomically replace " + target.getFileName() + " (file may be locked or read-only).";
            return false;
        }
        return true;
    }

    void ThemeManager::writeLastKnownGood (const th::ThemeDocument& doc) const
    {
        if (doc.id.empty() || th::isDangerousPath (doc.id))
            return;
        const auto file = backupsDir().getChildFile (juce::String::fromUTF8 (doc.id.c_str()) + ".lkg.mrtheme.json");
        const auto json = th::serializeThemeJson (doc);
        juce::String err;
        (void) atomicWriteVerified (file, json, [] (const std::string& s) {
            return th::parseThemeJson (s).okWithContrast();
        }, err);
    }

    std::optional<th::ThemeDocument> ThemeManager::loadLastKnownGood (const std::string& id) const
    {
        if (id.empty() || th::isDangerousPath (id))
            return std::nullopt;
        const auto file = backupsDir().getChildFile (juce::String::fromUTF8 (id.c_str()) + ".lkg.mrtheme.json");
        if (! file.existsAsFile())
            return std::nullopt;
        bool tooLarge = false;
        const auto utf8 = readFileUtf8 (file, th::kMaxLookBytes, tooLarge);
        if (tooLarge || utf8.empty())
            return std::nullopt;
        const auto parsed = th::parseThemeJson (utf8, file.getFileName().toStdString());
        if (parsed.okWithContrast())
            return parsed.theme;
        return std::nullopt;
    }

        // ---------------------------------------------------------------------- init & migration
    void ThemeManager::initialize (bool startWithFactoryLook)
    {
        ensureDirectories();
        loadIndex();
        const bool recoveredJournal = recoverInterruptedImportJournal();
        const juce::String recoveryNote = recoveredJournal ? state.lastError : juce::String();

        if (appSettings != nullptr)
        {
            state.publishEnabled = appSettings->getBoolValue (setup::key::publishLookEnabled, false);
            const auto pubPath = appSettings->getValue (setup::key::publishLookFolder);
            if (pubPath.isNotEmpty() && juce::File::isAbsolutePath (pubPath))
                state.publishFolder = juce::File (pubPath);
            setup::setReducedMotionEnabled (appSettings->getBoolValue (setup::key::reducedMotion, false));
        }

        scanUserDirectory (false);
        migrateLegacyCustomLook();

        // Resolve startup selection from app.settings
        std::string preferred = "studio-night";
        if (appSettings != nullptr)
        {
            const auto stored = appSettings->getValue ("look").toStdString();
            if (! stored.empty())
                preferred = stored;
        }
        state.preferredActiveId = preferred;

        if (startWithFactoryLook)
        {
            state.fallbackActive = false;
            (void) applyConfirmedLook ("studio-night", false);
            if (recoveryNote.isNotEmpty() && state.lastError.isEmpty())
                state.lastError = recoveryNote;
            return;
        }

        if (const auto entry = findEntry (preferred); entry && entry->status == EntryStatus::ok)
        {
            state.fallbackActive = false;
            (void) applyConfirmedLook (entry->id, false);
            if (recoveryNote.isNotEmpty() && state.lastError.isEmpty())
                state.lastError = recoveryNote;
            return;
        }

        // Preferred user look missing/broken/unsupported: try last-known-good snapshot first, else Studio Night.
        if (const auto lkg = loadLastKnownGood (preferred))
        {
            state.fallbackActive = true;
            state.activeId = preferred;
            state.lastError = "Restored last confirmed snapshot for '" + juce::String::fromUTF8 (preferred.c_str())
                              + "' because its file is missing or invalid. Use Repair or Locate in Theme Manager.";
            ui::applyThemeDocument (*lkg);
            syncUiAndBroadcast();
            return;
        }

        // Temporary fallback to Studio Night while preserving preferredActiveId for recovery
        const bool isFallback = (preferred != "studio-night");
        const auto fallbackMsg = isFallback
            ? ("Theme '" + juce::String::fromUTF8 (preferred.c_str())
               + "' could not be loaded. Temporarily using Studio Night while keeping your preference.")
            : recoveryNote;
        (void) applyConfirmedLook ("studio-night", false);
        state.preferredActiveId = preferred;
        state.fallbackActive = isFallback;
        state.lastError = fallbackMsg;
        if (isFallback || recoveryNote.isNotEmpty())
            listeners.call ([this] (Listener& l) { l.themeChanged (state); });
    }

    void ThemeManager::migrateLegacyCustomLook()
    {
        if (appSettings == nullptr)
            return;
        const auto raw = appSettings->getValue ("customLook");
        if (raw.trim().isEmpty())
            return;

        const std::string rawUtf8 = raw.toStdString();
        const std::string fp = th::hashBytesHex (rawUtf8);

        // Already migrated? Never duplicate or resurrect a deliberately deleted migrated theme!
        if (const auto it = index.legacyMigrations.find (fp); it != index.legacyMigrations.end())
        {
            const std::string migratedId = it->second;
            if (appSettings->getValue ("look") == ui::customLookId)
            {
                if (const auto entry = findEntry (migratedId); entry && entry->status == EntryStatus::ok)
                {
                    appSettings->setValue ("look", juce::String::fromUTF8 (migratedId.c_str()));
                    appSettings->saveIfNeeded();
                }
            }
            return;
        }

        const auto lines = juce::StringArray::fromLines (raw);
        if (lines.size() < 2)
        {
            state.legacyCustomRepairAvailable = true;
            state.legacyCustomRaw = raw;
            return;
        }
        const auto parsedInput = pal::parsePalette (lines[1].toStdString());
        if (! parsedInput)
        {
            state.legacyCustomRepairAvailable = true;
            state.legacyCustomRaw = raw;
            return;
        }
        const auto derived = pal::derive (*parsedInput);
        const auto contrast = th::validateContrast (derived.colours);
        if (! derived.passes() || ! contrast.passes())
        {
            state.legacyCustomRepairAvailable = true;
            state.legacyCustomRaw = raw;
            return;
        }

        th::ThemeDocument doc;
        doc.format = th::kThemeFormat;
        doc.schemaVersion = th::kSchemaVersion;
        doc.id = deterministicLegacyMigrationId (fp);
        doc.revision = 1;
        doc.name = lines[0].trim().isNotEmpty() ? lines[0].trim().toStdString() : "My Look";
        doc.description = "Migrated from your previous custom Look";
        doc.dark = derived.dark;
        doc.editorialHeadings = false;
        doc.glow = false;
        doc.radius = 8.0;
        doc.radiusSmall = 5.0;
        doc.colours = derived.colours;

        // If a previous crash already wrote the file with this deterministic ID, reuse it without duplicating.
        const auto targetFile = userThemesDir().getChildFile (juce::String::fromUTF8 (doc.id.c_str()) + ".mrtheme.json");
        bool verified = false;
        if (targetFile.existsAsFile())
        {
            bool tooLarge = false;
            const auto existing = readFileUtf8 (targetFile, th::kMaxLookBytes, tooLarge);
            if (! tooLarge && th::parseThemeJson (existing).okWithContrast())
                verified = true;
        }
        if (! verified)
        {
            const auto saveRes = saveUserTheme (doc, {}, false, Origin::user);
            if (! saveRes.ok)
            {
                state.lastError = "Legacy customLook migration deferred: " + saveRes.message;
                return;
            }
            // Verify by reopening from disk before remapping selected "custom"
            bool tooLarge = false;
            const auto reopened = readFileUtf8 (targetFile, th::kMaxLookBytes, tooLarge);
            verified = (! tooLarge && th::parseThemeJson (reopened).okWithContrast());
        }

        if (! verified)
            return;

        index.legacyMigrations[fp] = doc.id;
        (void) saveIndex();
        state.legacyCustomRepairAvailable = false;

        // Keep legacy `customLook` key untouched for rollback.
        // Only remap `look` if the user actually had `"custom"` selected!
        if (appSettings->getValue ("look") == ui::customLookId)
        {
            appSettings->setValue ("look", juce::String::fromUTF8 (doc.id.c_str()));
            appSettings->saveIfNeeded();
        }
        scanUserDirectory (false);
    }

    ThemeManager::OperationResult ThemeManager::repairLegacyCustomLook (const juce::String& name, const juce::String& codes, bool applyNow)
    {
        OperationResult res;
        const auto input = pal::parsePalette (codes.toStdString());
        if (! input)
        {
            res.message = "Enter two hex codes (canvas, signal) or five (canvas, panel, control, text, signal).";
            return res;
        }
        const auto derived = pal::derive (*input);
        const auto contrast = th::validateContrast (derived.colours);
        if (! derived.passes() || ! contrast.passes())
        {
            res.message = "Repaired palette still fails contrast checks.";
            return res;
        }
        th::ThemeDocument doc;
        doc.id = th::generateUserThemeId();
        doc.revision = 1;
        doc.name = name.trim().isNotEmpty() ? name.trim().toStdString() : "Repaired Look";
        doc.description = "Repaired from legacy custom Look";
        doc.dark = derived.dark;
        doc.colours = derived.colours;
        res = saveUserTheme (doc, {}, applyNow, Origin::user);
        if (res.ok && appSettings != nullptr)
        {
            const std::string fp = th::hashBytesHex (appSettings->getValue ("customLook").toStdString());
            index.legacyMigrations[fp] = doc.id;
            (void) saveIndex();
            state.legacyCustomRepairAvailable = false;
            syncUiAndBroadcast();
        }
        return res;
    }

    // ---------------------------------------------------------------------- scanning
    void ThemeManager::scanUserDirectory (bool detectExternalChanges)
    {
        std::vector<CatalogEntry> nextEntries;

        // 1. All 14 compiled factory Looks (read-only, exact canonical IDs)
        const auto factoryDocs = ui::factoryThemeDocuments();
        for (const auto& fdoc : factoryDocs)
        {
            CatalogEntry e;
            e.id = fdoc.id;
            e.origin = Origin::builtIn;
            e.status = EntryStatus::ok;
            e.favorite = index.favorites.count (e.id) > 0;
            e.readOnly = true;
            e.theme = fdoc;
            e.contrast = th::validateContrast (fdoc.colours);
            e.contentHash = th::contentFingerprint (fdoc);
            nextEntries.push_back (std::move (e));
        }

        // Track previous active file hash for external edit detection
        std::string prevActiveFileHash;
        if (const auto cur = findEntry (state.activeId))
            prevActiveFileHash = cur->fileHash;

        // 2. Scan ONLY `Themes/User/*.mrtheme.json` (never Backups/Trash/Staging/exchange)
        const auto udir = userThemesDir();
        std::map<std::string, std::string> fileStamps;
        std::set<std::string> seenIds;
        for (const auto& f : factoryDocs)
            seenIds.insert (f.id);

        if (udir.isDirectory())
        {
            auto files = udir.findChildFiles (juce::File::findFiles, false, "*.mrtheme.json");
            files.sort();
            for (const auto& file : files)
            {
                const auto fileName = file.getFileName().toStdString();
                if (fileName.find (".tmp.") != std::string::npos)
                    continue;
                if (! isContainedInManagedDir (file, udir))
                    continue;

                CatalogEntry e;
                e.file = file;
                e.readOnly = false;
                e.modifiedMs = file.getLastModificationTime().toMilliseconds();

                bool tooLarge = false;
                const auto utf8 = readFileUtf8 (file, th::kMaxLookBytes, tooLarge);
                if (tooLarge)
                {
                    fileStamps[fileName] = makeFileStamp (file, true, {});
                    e.id = file.getFileNameWithoutExtension().toStdString();
                    e.origin = Origin::user;
                    e.status = EntryStatus::invalidFile;
                    e.theme.id = e.id;
                    e.theme.name = fileName;
                    e.errors.push_back ({ fileName, "$", "File exceeds the 128 KiB limit." });
                    nextEntries.push_back (std::move (e));
                    continue;
                }

                e.fileHash = th::hashBytesHex (utf8);
                fileStamps[fileName] = makeFileStamp (file, false, e.fileHash);
                auto parsed = th::parseThemeJson (utf8, fileName);

                if (! parsed.ok())
                {
                    e.id = file.getFileNameWithoutExtension().toStdString();
                    e.origin = index.origins.count (e.id) ? index.origins.at (e.id) : Origin::user;
                    e.status = parsed.unsupportedVersion ? EntryStatus::unsupportedVersion : EntryStatus::invalidFile;
                    e.errors = std::move (parsed.errors);
                    e.theme.id = e.id;
                    e.theme.name = file.getFileNameWithoutExtension().toStdString();
                    nextEntries.push_back (std::move (e));
                    continue;
                }

                auto doc = std::move (*parsed.theme);
                if (th::isReservedFactoryId (doc.id) || seenIds.count (doc.id) > 0)
                {
                    e.id = file.getFileNameWithoutExtension().toStdString();
                    e.origin = Origin::user;
                    e.status = EntryStatus::invalidFile;
                    e.theme = std::move (doc);
                    e.errors.push_back ({ fileName, "id", "Theme ID collides with a built-in or duplicate Look ID." });
                    nextEntries.push_back (std::move (e));
                    continue;
                }

                seenIds.insert (doc.id);
                e.id = doc.id;
                e.origin = index.origins.count (e.id) ? index.origins.at (e.id) : Origin::user;
                e.favorite = index.favorites.count (e.id) > 0;
                e.contrast = std::move (parsed.contrast);
                e.contentHash = th::contentFingerprint (doc);
                e.status = e.contrast.passes() ? EntryStatus::ok : EntryStatus::contrastFailed;
                if (! e.contrast.passes())
                    e.errors.push_back ({ fileName, "colours", std::to_string (e.contrast.failureCount()) + " contrast check(s) failed." });
                e.theme = std::move (doc);
                nextEntries.push_back (std::move (e));
            }
        }

        // Keep stable sort: built-in 14 in canonical order, then user/imported sorted by name then ID
        if (nextEntries.size() > factoryDocs.size())
        {
            std::stable_sort (nextEntries.begin() + static_cast<std::ptrdiff_t> (factoryDocs.size()), nextEntries.end(),
                              [] (const CatalogEntry& a, const CatalogEntry& b) {
                                  if (a.theme.name != b.theme.name)
                                      return a.theme.name < b.theme.name;
                                  return a.id < b.id;
                              });
        }

        lastKnownFileStamps = std::move (fileStamps);
        state.entries = std::move (nextEntries);
        ++state.generation;

        // Sync valid user looks into ui::looks() so menus/pickers see them seamlessly
        std::vector<ui::Look> uiUserLooks;
        for (const auto& e : state.entries)
            if (e.origin != Origin::builtIn && e.status == EntryStatus::ok)
                uiUserLooks.push_back (ui::themeDocumentToLook (e.theme));
        ui::syncCatalogLooks (uiUserLooks);

        // Detect external edit to the active user theme
        if (detectExternalChanges && ! th::isReservedFactoryId (state.activeId))
        {
            if (const auto updated = findEntry (state.activeId))
            {
                const bool hashChanged = (! updated->fileHash.empty() && updated->fileHash != prevActiveFileHash);
                const bool isSelfWrite = (selfWrittenHashes.count (updated->id) > 0
                                          && selfWrittenHashes[updated->id] == updated->fileHash);
                const bool suppressed = index.suppressedExternalHashes.count (updated->fileHash) > 0;

                if (hashChanged && ! isSelfWrite && ! suppressed)
                {
                    if (updated->status == EntryStatus::ok)
                    {
                        previewExternalFileHash = updated->fileHash;
                        (void) startPreview (updated->theme, 15);
                        listeners.call ([&] (Listener& l) {
                            l.externalActiveThemeModified (updated->id, updated->theme, updated->fileHash);
                        });
                        return;
                    }
                    else
                    {
                        // External edit broke the active file: keep last valid appearance intact!
                        state.lastError = "External edit to active theme '" + juce::String::fromUTF8 (updated->theme.name.c_str())
                                          + "' failed validation; keeping previous valid appearance.";
                    }
                }
            }
        }
    }

    void ThemeManager::rescan()
    {
        scanUserDirectory (true);
        syncUiAndBroadcast();
    }

    void ThemeManager::setWatchingEnabled (bool enabled)
    {
        watching = enabled;
        if (watching || state.previewActive)
            startTimer (250);
        else
            stopTimer();
    }

    void ThemeManager::pollWatchedDirectory (bool bypassDebounce)
    {
        const auto udir = userThemesDir();
        if (! udir.isDirectory())
            return;

        std::map<std::string, std::string> current;
        auto files = udir.findChildFiles (juce::File::findFiles, false, "*.mrtheme.json");
        for (const auto& f : files)
        {
            const auto name = f.getFileName().toStdString();
            if (name.find (".tmp.") != std::string::npos)
                continue;
            if (! isContainedInManagedDir (f, udir))
                continue;
            bool tooLarge = false;
            const auto utf8 = readFileUtf8 (f, th::kMaxLookBytes, tooLarge);
            current[name] = makeFileStamp (f, tooLarge, tooLarge ? std::string() : th::hashBytesHex (utf8));
        }

        const auto now = juce::Time::currentTimeMillis();
        if (current != lastKnownFileStamps)
        {
            if (! pendingRescan)
            {
                pendingRescan = true;
                pendingRescanSinceMs = now;
            }
            if (bypassDebounce)
            {
                pendingRescan = false;
                rescan();
            }
            return;
        }

        if (pendingRescan && (bypassDebounce || (now - pendingRescanSinceMs) >= 350))
        {
            pendingRescan = false;
            rescan();
        }
    }

    void ThemeManager::timerCallback()
    {
        ++tickCounter;
        // 1-second preview countdown tick (timer runs at 250ms)
        if (state.previewActive && (tickCounter % 4 == 0))
        {
            if (state.previewSecondsRemaining > 0)
                --state.previewSecondsRemaining;
            if (state.previewSecondsRemaining <= 0)
            {
                revertPreview (true);
            }
            else
            {
                listeners.call ([this] (Listener& l) { l.themeChanged (state); });
            }
        }
        // Poll managed User/ dir every 500ms when watching
        if (watching && (tickCounter % 2 == 0))
            pollWatchedDirectory (false);
    }

    ThemeManager::CatalogSnapshot ThemeManager::snapshot() const { return state; }

    std::optional<ThemeManager::CatalogEntry> ThemeManager::findEntry (const std::string& id) const
    {
        for (const auto& e : state.entries)
            if (e.id == id)
                return e;
        return std::nullopt;
    }

    void ThemeManager::syncUiAndBroadcast()
    {
        if (onBroadcastLookChange)
            onBroadcastLookChange();
        listeners.call ([this] (Listener& l) { l.themeChanged (state); });
    }

    // ---------------------------------------------------------------------- apply / preview / undo
    ThemeManager::OperationResult ThemeManager::applyConfirmedLook (const std::string& id, bool persist)
    {
        OperationResult res;
        const auto entry = findEntry (id);
        if (! entry)
        {
            res.message = "Theme '" + juce::String::fromUTF8 (id.c_str()) + "' was not found.";
            return res;
        }
        if (entry->status != EntryStatus::ok || ! entry->contrast.passes())
        {
            res.errors = entry->errors;
            res.message = "Theme '" + juce::String::fromUTF8 (entry->theme.name.c_str()) + "' cannot be applied because validation failed.";
            return res;
        }

        if (! state.activeId.empty() && state.activeId != id)
            state.previousActiveId = state.activeId;

        state.previewActive = false;
        state.previewTheme.reset();
        state.previewSecondsRemaining = 0;
        previewExternalFileHash.clear();

        state.activeId = entry->id;
        state.preferredActiveId = entry->id;
        state.fallbackActive = false;
        state.lastError.clear();

        ui::applyThemeDocument (entry->theme);

        if (persist && appSettings != nullptr)
        {
            appSettings->setValue ("look", juce::String::fromUTF8 (entry->id.c_str()));
            if (! appSettings->saveIfNeeded())
                state.lastError = "Applied temporarily, but could not save app.settings.";
        }

        if (entry->origin != Origin::builtIn)
            writeLastKnownGood (entry->theme);

        if (state.publishEnabled)
            (void) publishConfirmedLookNow();

        if (! watching)
            stopTimer();

        syncUiAndBroadcast();
        res.ok = true;
        res.id = entry->id;
        res.message = "Applied " + juce::String::fromUTF8 (entry->theme.name.c_str()) + ".";
        return res;
    }

    ThemeManager::OperationResult ThemeManager::undoApply()
    {
        if (state.previousActiveId.empty())
            return { false, {}, "No previous Look to restore.", {}, false };
        const auto target = state.previousActiveId;
        return applyConfirmedLook (target, true);
    }

    ThemeManager::OperationResult ThemeManager::resetAppearance()
    {
        return applyConfirmedLook ("studio-night", true);
    }

    ThemeManager::OperationResult ThemeManager::startPreview (const th::ThemeDocument& candidate, int durationSeconds)
    {
        OperationResult res;
        auto docErrors = th::validateDocument (candidate);
        auto contrast = th::validateContrast (candidate.colours);
        if (! docErrors.empty() || ! contrast.passes())
        {
            res.errors = std::move (docErrors);
            res.message = "Cannot preview an invalid theme (" + juce::String (contrast.failureCount()) + " contrast failures).";
            return res;
        }
        state.previewActive = true;
        state.previewTheme = candidate;
        state.previewSecondsRemaining = std::clamp (durationSeconds, 1, 120);
        // Apply live to UI ONLY -- NEVER persist to app.settings and NEVER publish current-look.json!
        ui::applyThemeDocument (candidate);
        startTimer (250);
        syncUiAndBroadcast();
        res.ok = true;
        res.id = candidate.id;
        res.message = "Previewing " + juce::String::fromUTF8 (candidate.name.c_str()) + ".";
        return res;
    }

    void ThemeManager::revertPreview (bool suppressExternalHash)
    {
        if (! state.previewActive)
            return;
        if (suppressExternalHash && ! previewExternalFileHash.empty())
        {
            index.suppressedExternalHashes.insert (previewExternalFileHash);
            (void) saveIndex();
        }
        previewExternalFileHash.clear();
        state.previewActive = false;
        state.previewTheme.reset();
        state.previewSecondsRemaining = 0;

        if (const auto confirmed = findEntry (state.activeId); confirmed && confirmed->status == EntryStatus::ok)
            ui::applyThemeDocument (confirmed->theme);
        else if (const auto lkg = loadLastKnownGood (state.activeId))
            ui::applyThemeDocument (*lkg);
        else
            ui::applyLook ("studio-night");

        if (! watching)
            stopTimer();
        syncUiAndBroadcast();
    }

    void ThemeManager::suppressExternalHash (const std::string& fileHash)
    {
        if (fileHash.empty())
            return;
        index.suppressedExternalHashes.insert (fileHash);
        (void) saveIndex();
    }

    std::vector<std::string> ThemeManager::describeDocumentDiff (const th::ThemeDocument& base,
                                                                 const th::ThemeDocument& updated)
    {
        std::vector<std::string> out;
        if (base.name != updated.name)
            out.push_back ("name: '" + base.name + "' -> '" + updated.name + "'");
        if (base.description != updated.description)
            out.push_back ("description changed");
        if (base.creator != updated.creator)
            out.push_back ("creator: '" + base.creator + "' -> '" + updated.creator + "'");
        if (base.tags != updated.tags)
            out.push_back ("tags changed");
        if (base.dark != updated.dark)
            out.push_back (std::string ("dark: ") + (base.dark ? "true" : "false") + " -> " + (updated.dark ? "true" : "false"));
        if (base.editorialHeadings != updated.editorialHeadings)
            out.push_back (std::string ("editorialHeadings: ") + (base.editorialHeadings ? "true" : "false")
                           + " -> " + (updated.editorialHeadings ? "true" : "false"));
        if (base.glow != updated.glow)
            out.push_back (std::string ("glow: ") + (base.glow ? "true" : "false") + " -> " + (updated.glow ? "true" : "false"));
        if (std::abs (base.radius - updated.radius) > 1e-6)
            out.push_back ("radius: " + std::to_string (static_cast<int> (std::round (base.radius)))
                           + " -> " + std::to_string (static_cast<int> (std::round (updated.radius))));
        if (std::abs (base.radiusSmall - updated.radiusSmall) > 1e-6)
            out.push_back ("radiusSmall: " + std::to_string (static_cast<int> (std::round (base.radiusSmall)))
                           + " -> " + std::to_string (static_cast<int> (std::round (updated.radiusSmall))));
        for (const char* tok : th::canonicalTokenNames())
        {
            const auto ia = base.colours.find (tok);
            const auto ib = updated.colours.find (tok);
            if (ia != base.colours.end() && ib != updated.colours.end() && ia->second != ib->second)
            {
                const bool alpha = (std::string_view (tok) == "accentSoft");
                out.push_back (std::string (tok) + ": "
                               + th::formatFileHex (ia->second, alpha)
                               + " -> "
                               + th::formatFileHex (ib->second, alpha));
            }
        }
        return out;
    }

    // ---------------------------------------------------------------------- CRUD & lifecycle
    ThemeManager::OperationResult ThemeManager::saveUserTheme (th::ThemeDocument doc,
                                                               const std::string& expectedFileHash,
                                                               bool alsoApply,
                                                               Origin origin)
    {
        OperationResult res;
        if (doc.id.empty())
            doc.id = th::generateUserThemeId();
        if (th::isReservedFactoryId (doc.id))
        {
            res.message = "Built-in Looks are read-only. Use Duplicate or Save As to create your own editable Look.";
            return res;
        }
        if (! th::isUserThemeId (doc.id) || th::isDangerousPath (doc.id))
        {
            res.message = "Invalid user theme ID.";
            return res;
        }

        doc.format = th::kThemeFormat;
        doc.schemaVersion = th::kSchemaVersion;
        if (doc.revision < 1)
            doc.revision = 1;

        auto errors = th::validateDocument (doc);
        const auto contrast = th::validateContrast (doc.colours);
        if (! errors.empty() || ! contrast.passes())
        {
            res.errors = std::move (errors);
            res.message = ! res.errors.empty()
                ? juce::String::fromUTF8 (formatFirstErrors (res.errors).c_str())
                : juce::String (contrast.failureCount()) + " contrast check(s) failed. Use Repair Preview before saving.";
            return res;
        }

        ensureDirectories();
        const auto target = userThemesDir().getChildFile (juce::String::fromUTF8 (doc.id.c_str()) + ".mrtheme.json");
        if (! isContainedInManagedDir (target, userThemesDir()))
        {
            res.message = "Target path escapes the managed Themes/User folder.";
            return res;
        }

        // Stale concurrent write check & backup previous version
        if (target.existsAsFile())
        {
            bool tooLarge = false;
            const auto existingUtf8 = readFileUtf8 (target, th::kMaxLookBytes, tooLarge);
            const auto currentDiskHash = th::hashBytesHex (existingUtf8);
            if (! expectedFileHash.empty() && currentDiskHash != expectedFileHash)
            {
                res.staleWriteConflict = true;
                res.message = "The theme file on disk was modified externally. Reload or Save As a new copy.";
                return res;
            }
            const auto prevBackup = backupsDir().getChildFile (juce::String::fromUTF8 (doc.id.c_str()) + ".prev.mrtheme.json");
            juce::String backupErr;
            (void) atomicWriteVerified (prevBackup, existingUtf8, nullptr, backupErr);
        }

        const std::string json = th::serializeThemeJson (doc);
        juce::String writeErr;
        if (! atomicWriteVerified (target, json, [&doc] (const std::string& reread) {
                const auto parsed = th::parseThemeJson (reread);
                return parsed.okWithContrast() && parsed.theme->id == doc.id && th::canonicalContentEqual (*parsed.theme, doc);
            }, writeErr))
        {
            res.message = "Could not save theme: " + writeErr;
            return res;
        }

        selfWrittenHashes[doc.id] = th::hashBytesHex (json);
        index.origins[doc.id] = (origin == Origin::imported) ? Origin::imported : Origin::user;
        (void) saveIndex();
        writeLastKnownGood (doc);

        scanUserDirectory (false);

        if (alsoApply || state.activeId == doc.id)
        {
            (void) applyConfirmedLook (doc.id, true);
        }
        else
        {
            syncUiAndBroadcast();
        }

        res.ok = true;
        res.id = doc.id;
        res.message = "Saved " + juce::String::fromUTF8 (doc.name.c_str()) + ".";
        return res;
    }

    ThemeManager::OperationResult ThemeManager::duplicateLook (const std::string& sourceId, const std::string& newName)
    {
        const auto src = findEntry (sourceId);
        if (! src)
            return { false, {}, "Source Look not found.", {}, false };
        th::ThemeDocument copy = src->theme;
        copy.id = th::generateUserThemeId();
        copy.revision = 1;
        copy.name = ! newName.empty() ? newName : (src->theme.name + " Copy");
        return saveUserTheme (std::move (copy), {}, false, Origin::user);
    }

    ThemeManager::OperationResult ThemeManager::renameLook (const std::string& id, const std::string& newName)
    {
        const auto entry = findEntry (id);
        if (! entry)
            return { false, {}, "Theme not found.", {}, false };
        if (entry->readOnly)
            return { false, {}, "Built-in Looks cannot be renamed.", {}, false };
        th::ThemeDocument updated = entry->theme;
        updated.name = newName;
        updated.revision = std::max (1, updated.revision + 1);
        return saveUserTheme (std::move (updated), entry->fileHash, state.activeId == id, entry->origin);
    }

    bool ThemeManager::setFavorite (const std::string& id, bool favorite)
    {
        if (! findEntry (id))
            return false;
        if (favorite)
            index.favorites.insert (id);
        else
            index.favorites.erase (id);
        (void) saveIndex();
        for (auto& e : state.entries)
            if (e.id == id)
                e.favorite = favorite;
        ++state.generation;
        listeners.call ([this] (Listener& l) { l.themeChanged (state); });
        return true;
    }

    ThemeManager::OperationResult ThemeManager::moveToTrash (const std::string& id)
    {
        OperationResult res;
        const auto entry = findEntry (id);
        if (! entry)
        {
            res.message = "Theme not found.";
            return res;
        }
        if (entry->readOnly || th::isReservedFactoryId (id))
        {
            res.message = "Built-in Looks are read-only and cannot be removed.";
            return res;
        }
        if (! entry->file.existsAsFile() || ! isContainedInManagedDir (entry->file, userThemesDir()))
        {
            res.message = "Theme file is outside the managed folder and cannot be removed.";
            return res;
        }

        // If deleting the active theme, choose & persist a safe replacement FIRST; cancel if persistence fails.
        if (state.activeId == id)
        {
            const std::string replacement = "studio-night";
            if (appSettings != nullptr)
            {
                appSettings->setValue ("look", juce::String::fromUTF8 (replacement.c_str()));
                if (! appSettings->saveIfNeeded())
                {
                    res.message = "Cancelled removal because the fallback Look could not be saved to app.settings.";
                    return res;
                }
            }
            const auto switchRes = applyConfirmedLook (replacement, false);
            if (! switchRes.ok)
            {
                res.message = "Cancelled removal because switching to fallback Look failed.";
                return res;
            }
        }

        ensureDirectories();
        const auto trashed = trashDir().getChildFile (entry->file.getFileName());
        if (trashed.existsAsFile())
            trashed.deleteFile();
        if (! entry->file.moveFileTo (trashed))
        {
            res.message = "Could not move theme file to Trash.";
            return res;
        }

        lastTrashedFile = trashed;
        lastTrashedId = id;
        lastTrashedOrigin = entry->origin;
        state.canUndoTrash = true;
        state.lastTrashedName = juce::String::fromUTF8 (entry->theme.name.c_str());

        index.favorites.erase (id);
        index.origins.erase (id);
        (void) saveIndex();

        scanUserDirectory (false);
        syncUiAndBroadcast();

        res.ok = true;
        res.id = id;
        res.message = "Moved " + state.lastTrashedName + " to Trash.";
        return res;
    }

    ThemeManager::OperationResult ThemeManager::undoTrash()
    {
        OperationResult res;
        if (! state.canUndoTrash || ! lastTrashedFile.existsAsFile())
        {
            res.message = "No trashed Look to restore.";
            return res;
        }
        const auto dest = userThemesDir().getChildFile (lastTrashedFile.getFileName());
        if (! isContainedInManagedDir (dest, userThemesDir()))
        {
            res.message = "Refused restoring outside managed directory.";
            return res;
        }
        if (! lastTrashedFile.moveFileTo (dest))
        {
            res.message = "Could not restore trashed file.";
            return res;
        }
        index.origins[lastTrashedId] = lastTrashedOrigin;
        (void) saveIndex();
        const auto restoredId = lastTrashedId;
        state.canUndoTrash = false;
        state.lastTrashedName.clear();
        lastTrashedFile = juce::File();
        lastTrashedId.clear();

        scanUserDirectory (false);
        syncUiAndBroadcast();
        res.ok = true;
        res.id = restoredId;
        res.message = "Restored theme from Trash.";
        return res;
    }

    bool ThemeManager::hasPreviousVersion (const std::string& id) const
    {
        if (id.empty() || th::isReservedFactoryId (id) || th::isDangerousPath (id))
            return false;
        return backupsDir().getChildFile (juce::String::fromUTF8 (id.c_str()) + ".prev.mrtheme.json").existsAsFile();
    }

    ThemeManager::OperationResult ThemeManager::restorePreviousVersion (const std::string& id)
    {
        OperationResult res;
        if (! hasPreviousVersion (id))
        {
            res.message = "No previous saved version found for this Look.";
            return res;
        }
        const auto prevFile = backupsDir().getChildFile (juce::String::fromUTF8 (id.c_str()) + ".prev.mrtheme.json");
        bool tooLarge = false;
        const auto utf8 = readFileUtf8 (prevFile, th::kMaxLookBytes, tooLarge);
        if (tooLarge)
        {
            res.message = "Backup file is too large.";
            return res;
        }
        const auto parsed = th::parseThemeJson (utf8, prevFile.getFileName().toStdString());
        if (! parsed.okWithContrast())
        {
            res.errors = parsed.errors;
            res.message = "Previous backup failed validation.";
            return res;
        }
        return saveUserTheme (*parsed.theme, {}, state.activeId == id, Origin::user);
    }

    // ---------------------------------------------------------------------- import & export
    ThemeManager::ImportPlan ThemeManager::analyzeImportFile (const juce::File& file) const
    {
        ImportPlan plan;
        plan.sourceFile = file;
        const std::string fileName = file.getFileName().toStdString();
        if (! file.existsAsFile())
        {
            plan.topLevelErrors.push_back ({ fileName, "$", "File does not exist." });
            return plan;
        }
        bool tooLarge = false;
        const auto utf8 = readFileUtf8 (file, th::kMaxPackBytes, tooLarge);
        if (tooLarge)
        {
            plan.topLevelErrors.push_back ({ fileName, "$", "File exceeds the 8 MiB maximum import size." });
            return plan;
        }

        auto classifyDoc = [this] (ImportPlanItem& item, const th::ThemeDocument& doc, bool matchedFactory, bool identicalFactory) {
            if (matchedFactory && identicalFactory)
            {
                item.conflict = ImportPlanItem::ConflictKind::identicalToFactory;
                item.action = ImportPlanItem::Action::skip;
                item.existingId = doc.id;
                item.diffSummary = "Identical to built-in Look";
                return;
            }
            if (th::isReservedFactoryId (doc.id))
            {
                // Factory ID with modified colours: must be imported as a new user copy, never replacing built-in
                item.conflict = ImportPlanItem::ConflictKind::sameIdChangedContent;
                item.action = ImportPlanItem::Action::keepBothNewId;
                item.existingId = doc.id;
                if (const auto fac = findEntry (doc.id))
                    item.diffSummary = summarizeTokenDiff (fac->theme, doc) + " (imports as editable user copy)";
                else
                    item.diffSummary = "Factory ID -- imports as editable user copy";
                return;
            }
            // Check existing user entry by stable ID first, then canonical content fingerprint
            const auto fp = th::contentFingerprint (doc);
            if (const auto existing = findEntry (doc.id))
            {
                item.existingId = existing->id;
                if (existing->contentHash == fp)
                {
                    item.conflict = ImportPlanItem::ConflictKind::identicalToExisting;
                    item.action = ImportPlanItem::Action::skip;
                    item.diffSummary = "Unchanged (matches existing Look)";
                }
                else
                {
                    item.conflict = ImportPlanItem::ConflictKind::sameIdChangedContent;
                    item.action = ImportPlanItem::Action::keepBothNewId; // Never overwrite silently!
                    item.diffSummary = summarizeTokenDiff (existing->theme, doc);
                }
                return;
            }
            for (const auto& e : state.entries)
            {
                if (e.status == EntryStatus::ok && e.contentHash == fp)
                {
                    item.conflict = ImportPlanItem::ConflictKind::identicalToExisting;
                    item.action = ImportPlanItem::Action::skip;
                    item.existingId = e.id;
                    item.diffSummary = "Identical content to '" + e.theme.name + "'";
                    return;
                }
            }
            item.conflict = ImportPlanItem::ConflictKind::none;
            item.action = ImportPlanItem::Action::importNew;
            item.diffSummary = "New Look";
        };

        // Detect root format
        const auto peekPack = utf8.find (th::kPackFormat) != std::string::npos;
        const auto peekLegacy = utf8.find (th::kLegacyReferenceFormat) != std::string::npos;

        if (peekLegacy)
        {
            plan.isLegacyReference = true;
            const auto legacy = th::parseLegacyReferenceJson (utf8, ui::factoryThemeDocuments(), fileName);
            plan.topLevelErrors = legacy.errors;
            for (const auto& le : legacy.entries)
            {
                ImportPlanItem item;
                item.sourceIndex = le.index;
                item.sourceLabel = le.theme.name;
                item.theme = le.theme;
                item.contrast = le.contrast;
                item.glowRestored = le.glowRestored;
                if (! le.contrast.passes())
                {
                    item.conflict = ImportPlanItem::ConflictKind::invalid;
                    item.action = ImportPlanItem::Action::skip;
                    item.diffSummary = std::to_string (le.contrast.failureCount()) + " contrast failure(s)";
                }
                else
                {
                    classifyDoc (item, le.theme, le.matchedFactoryId, le.identicalToFactory);
                }
                plan.items.push_back (std::move (item));
            }
            if (plan.items.size() > 1u && plan.hasAnyErrors())
            {
                plan.failedPackDefaultSkipped = true;
                for (auto& item : plan.items)
                    item.action = ImportPlanItem::Action::skip;
            }
            return plan;
        }

        if (peekPack)
        {
            plan.isPack = true;
            const auto packRes = th::parseThemePackJson (utf8, fileName);
            if (! packRes.ok())
                plan.topLevelErrors = packRes.errors;
            for (const auto& pe : packRes.entries)
            {
                ImportPlanItem item;
                item.sourceIndex = pe.index;
                item.theme = pe.theme;
                item.contrast = pe.contrast;
                item.errors = pe.errors;
                item.sourceLabel = pe.theme ? pe.theme->name : ("Entry #" + std::to_string (pe.index + 1));
                if (! pe.okWithContrast())
                {
                    item.conflict = ImportPlanItem::ConflictKind::invalid;
                    item.action = ImportPlanItem::Action::skip;
                    item.diffSummary = ! pe.errors.empty()
                        ? formatFirstErrors (pe.errors)
                        : (std::to_string (pe.contrast.failureCount()) + " contrast failure(s)");
                }
                else
                {
                    classifyDoc (item, *pe.theme, false, false);
                }
                plan.items.push_back (std::move (item));
            }
            // Section 5 #4 failed-pack safeguard: if ANY entry in a pack is invalid,
            // default ALL entries to Skip (zero writes) until the user explicitly opts into the valid subset.
            if (plan.items.size() > 1u && plan.hasAnyErrors())
            {
                plan.failedPackDefaultSkipped = true;
                for (auto& item : plan.items)
                    item.action = ImportPlanItem::Action::skip;
            }
            return plan;
        }

        // Single .mrtheme.json
        const auto single = th::parseThemeJson (utf8, fileName);
        ImportPlanItem item;
        item.sourceIndex = 0;
        item.theme = single.theme;
        item.contrast = single.contrast;
        item.errors = single.errors;
        item.sourceLabel = single.theme ? single.theme->name : fileName;
        if (! single.okWithContrast())
        {
            plan.topLevelErrors = single.errors;
            item.conflict = ImportPlanItem::ConflictKind::invalid;
            item.action = ImportPlanItem::Action::skip;
            item.diffSummary = ! single.errors.empty()
                ? formatFirstErrors (single.errors)
                : (std::to_string (single.contrast.failureCount()) + " contrast failure(s)");
        }
        else
        {
            classifyDoc (item, *single.theme, false, false);
        }
        plan.items.push_back (std::move (item));
        return plan;
    }

    int ThemeManager::prepareFailedPackSubset (ImportPlan& plan)
    {
        int selected = 0;
        for (auto& item : plan.items)
        {
            const bool valid = item.theme.has_value()
                               && item.errors.empty()
                               && item.contrast.passes()
                               && item.conflict != ImportPlanItem::ConflictKind::invalid;
            if (! valid)
            {
                item.action = ImportPlanItem::Action::skip;
                item.replaceConfirmed = false;
                continue;
            }
            switch (item.conflict)
            {
                case ImportPlanItem::ConflictKind::none:
                    item.action = ImportPlanItem::Action::importNew;
                    ++selected;
                    break;
                case ImportPlanItem::ConflictKind::sameIdChangedContent:
                    item.action = ImportPlanItem::Action::keepBothNewId;
                    item.replaceConfirmed = false;
                    ++selected;
                    break;
                case ImportPlanItem::ConflictKind::identicalToExisting:
                case ImportPlanItem::ConflictKind::identicalToFactory:
                case ImportPlanItem::ConflictKind::invalid:
                    item.action = ImportPlanItem::Action::skip;
                    item.replaceConfirmed = false;
                    break;
            }
        }
        plan.failedPackDefaultSkipped = false;
        return selected;
    }

    bool ThemeManager::recoverInterruptedImportJournal()
    {
        const auto journal = importJournalFile();
        if (! journal.existsAsFile())
            return false;

        bool tooLarge = false;
        const auto utf8 = readFileUtf8 (journal, th::kMaxPackBytes, tooLarge);
        const auto parsed = tooLarge ? juce::var() : juce::JSON::parse (juce::String::fromUTF8 (utf8.c_str()));

        auto resolveInDir = [] (const juce::String& pathStr, const juce::File& dir) -> juce::File
        {
            if (pathStr.isEmpty())
                return {};
            return juce::File::isAbsolutePath (pathStr) ? juce::File (pathStr) : dir.getChildFile (pathStr);
        };

        if (auto* rootObj = parsed.getDynamicObject())
        {
            if (const auto* entries = rootObj->getProperty ("entries").getArray())
            {
                for (const auto& entryVar : *entries)
                {
                    auto* eObj = entryVar.getDynamicObject();
                    if (eObj == nullptr)
                        continue;

                    const bool hadExisting = static_cast<bool> (eObj->getProperty ("hadExisting"));
                    const auto target = resolveInDir (eObj->getProperty ("targetPath").toString(), userThemesDir());
                    const auto backup = resolveInDir (eObj->getProperty ("backupPath").toString(), backupsDir());
                    const auto staged = resolveInDir (eObj->getProperty ("stagedPath").toString(), stagingDir());

                    if (hadExisting)
                    {
                        if (target != juce::File() && backup != juce::File()
                            && isContainedInManagedDir (target, userThemesDir())
                            && isContainedInManagedDir (backup, backupsDir())
                            && backup.existsAsFile())
                        {
                            if (target.existsAsFile())
                                (void) target.deleteFile();
                            (void) backup.moveFileTo (target);
                        }
                    }
                    else
                    {
                        if (target != juce::File()
                            && isContainedInManagedDir (target, userThemesDir())
                            && target.existsAsFile())
                        {
                            (void) target.deleteFile();
                        }
                    }

                    if (staged != juce::File()
                        && isContainedInManagedDir (staged, stagingDir())
                        && staged.existsAsFile())
                    {
                        (void) staged.deleteFile();
                    }
                }
            }
        }

        (void) journal.deleteFile();
        if (stagingDir().isDirectory())
        {
            for (const auto& stray : stagingDir().findChildFiles (juce::File::findFiles, false, "*.staged.mrtheme.json"))
                if (isContainedInManagedDir (stray, stagingDir()))
                    (void) stray.deleteFile();
        }

        state.lastError = "Recovered from an interrupted theme import and restored previous Looks cleanly.";
        scanUserDirectory (false);
        return true;
    }

    ThemeManager::OperationResult ThemeManager::commitImportPlan (const ImportPlan& plan)
    {
        OperationResult res;
        ensureDirectories();

        struct StagedWrite
        {
            th::ThemeDocument doc;
            juce::File stagedFile;
            juce::File targetFile;
            juce::File backupFile;
            bool hadExisting = false;
        };
        std::vector<StagedWrite> staged;

        // Phase 1: stage & verify every selected valid item before touching User/
        for (const auto& item : plan.items)
        {
            if (item.action == ImportPlanItem::Action::skip)
                continue;
            if (! item.theme || ! item.errors.empty() || ! item.contrast.passes())
            {
                res.message = "Refused importing invalid entry '" + juce::String::fromUTF8 (item.sourceLabel.c_str()) + "'.";
                return res;
            }
            th::ThemeDocument doc = *item.theme;
            if (item.action == ImportPlanItem::Action::keepBothNewId || th::isReservedFactoryId (doc.id))
            {
                doc.id = th::generateUserThemeId();
                doc.revision = 1;
            }
            else if (item.action == ImportPlanItem::Action::importNew && ! th::isUserThemeId (doc.id))
            {
                doc.id = th::generateUserThemeId();
            }

            const auto target = userThemesDir().getChildFile (juce::String::fromUTF8 (doc.id.c_str()) + ".mrtheme.json");
            if (! isContainedInManagedDir (target, userThemesDir()))
            {
                res.message = "Import target escaped managed Themes/User directory.";
                return res;
            }
            const auto stagedFile = stagingDir().getChildFile (juce::String::fromUTF8 (doc.id.c_str()) + ".staged.mrtheme.json");
            const auto json = th::serializeThemeJson (doc);
            juce::String err;
            if (! atomicWriteVerified (stagedFile, json, [&doc] (const std::string& reread) {
                    const auto parsed = th::parseThemeJson (reread);
                    return parsed.okWithContrast() && parsed.theme->id == doc.id;
                }, err))
            {
                for (const auto& s : staged)
                    s.stagedFile.deleteFile();
                res.message = "Import staging failed: " + err;
                return res;
            }
            StagedWrite sw;
            sw.doc = std::move (doc);
            sw.stagedFile = stagedFile;
            sw.targetFile = target;
            sw.hadExisting = target.existsAsFile();
            sw.backupFile = backupsDir().getChildFile (juce::String::fromUTF8 (sw.doc.id.c_str()) + ".import-bak.mrtheme.json");
            staged.push_back (std::move (sw));
        }

        if (staged.empty())
        {
            res.ok = ! plan.failedPackDefaultSkipped;
            res.message = plan.failedPackDefaultSkipped
                ? "Pack contains invalid Looks; zero Looks imported until you explicitly select the valid subset."
                : "No new Looks selected for import.";
            return res;
        }

        // Phase 1.5: back up all existing targets and write on-disk recovery journal BEFORE moving into User/
        auto cleanupStagingAndBackups = [&] ()
        {
            for (const auto& s : staged)
            {
                if (s.stagedFile.existsAsFile())
                    (void) s.stagedFile.deleteFile();
                if (s.backupFile.existsAsFile())
                    (void) s.backupFile.deleteFile();
            }
        };

        for (const auto& sw : staged)
        {
            if (sw.hadExisting)
            {
                if (! sw.targetFile.copyFileTo (sw.backupFile))
                {
                    cleanupStagingAndBackups();
                    res.message = "Import aborted because an existing Look could not be backed up before replacing.";
                    return res;
                }
            }
        }

        {
            auto rootObj = std::make_unique<juce::DynamicObject>();
            rootObj->setProperty ("format", "mr-music-studio.import-journal");
            rootObj->setProperty ("schemaVersion", 1);
            juce::Array<juce::var> jEntries;
            for (const auto& sw : staged)
            {
                auto eObj = std::make_unique<juce::DynamicObject>();
                eObj->setProperty ("id", juce::String::fromUTF8 (sw.doc.id.c_str()));
                eObj->setProperty ("stagedPath", sw.stagedFile.getFullPathName());
                eObj->setProperty ("targetPath", sw.targetFile.getFullPathName());
                eObj->setProperty ("backupPath", sw.hadExisting ? sw.backupFile.getFullPathName() : juce::String());
                eObj->setProperty ("hadExisting", sw.hadExisting);
                jEntries.add (juce::var (eObj.release()));
            }
            rootObj->setProperty ("entries", jEntries);
            const auto journalJson = juce::JSON::toString (juce::var (rootObj.release()), false).toStdString();
            juce::String jErr;
            if (! atomicWriteVerified (importJournalFile(), journalJson, [] (const std::string& content) {
                    return juce::JSON::parse (juce::String::fromUTF8 (content.c_str())).isObject();
                }, jErr))
            {
                cleanupStagingAndBackups();
                res.message = "Import aborted because recovery journal could not be written: " + jErr;
                return res;
            }
        }

        // Phase 2: commit with backup rollback if any move fails
        std::vector<std::size_t> committed;
        for (std::size_t i = 0; i < staged.size(); ++i)
        {
            auto& sw = staged[i];
            if (! sw.stagedFile.moveFileTo (sw.targetFile))
            {
                // Rollback committed files
                for (auto idx : committed)
                {
                    auto& prev = staged[idx];
                    if (prev.hadExisting && prev.backupFile.existsAsFile())
                    {
                        if (prev.targetFile.existsAsFile())
                            (void) prev.targetFile.deleteFile();
                        (void) prev.backupFile.moveFileTo (prev.targetFile);
                    }
                    else
                    {
                        (void) prev.targetFile.deleteFile();
                    }
                }
                cleanupStagingAndBackups();
                (void) importJournalFile().deleteFile();
                res.message = "Import interrupted while committing files; rolled back all changes.";
                return res;
            }
            committed.push_back (i);
        }

        for (const auto& sw : staged)
        {
            if (sw.backupFile.existsAsFile())
                (void) sw.backupFile.deleteFile();
            const auto json = th::serializeThemeJson (sw.doc);
            selfWrittenHashes[sw.doc.id] = th::hashBytesHex (json);
            index.origins[sw.doc.id] = Origin::imported;
            writeLastKnownGood (sw.doc);
        }
        (void) saveIndex();
        (void) importJournalFile().deleteFile();

        // Import does NOT apply a theme unless the user separately chooses to apply it.
        scanUserDirectory (false);
        syncUiAndBroadcast();

        res.ok = true;
        res.id = staged.front().doc.id;
        res.message = "Imported " + juce::String (static_cast<int> (staged.size())) + " Look(s).";
        return res;
    }

    th::ThemeDocument ThemeManager::makePortableCopy (const CatalogEntry& entry) const
    {
        th::ThemeDocument copy = entry.theme;
        copy.format = th::kThemeFormat;
        copy.schemaVersion = th::kSchemaVersion;
        if (entry.origin == Origin::builtIn || th::isReservedFactoryId (copy.id))
        {
            copy.id = th::generateUserThemeId();
            copy.revision = 1;
        }
        return copy;
    }

    std::string ThemeManager::buildExportPreviewJson (const std::string& id) const
    {
        const auto entry = findEntry (id);
        if (! entry)
            return {};
        return th::serializeThemeJson (makePortableCopy (*entry));
    }

    ThemeManager::OperationResult ThemeManager::exportSingleTheme (const std::string& id, const juce::File& destFile) const
    {
        OperationResult res;
        const auto entry = findEntry (id);
        if (! entry || entry->status != EntryStatus::ok)
        {
            res.message = "Selected Look is not valid for export.";
            return res;
        }
        const auto portable = makePortableCopy (*entry);
        const auto json = th::serializeThemeJson (portable);
        juce::String err;
        if (! atomicWriteVerified (destFile, json, [] (const std::string& s) {
                return th::parseThemeJson (s).okWithContrast();
            }, err))
        {
            res.message = "Export failed: " + err;
            return res;
        }
        res.ok = true;
        res.id = portable.id;
        res.message = "Exported " + juce::String::fromUTF8 (portable.name.c_str()) + " to " + destFile.getFileName() + ".";
        return res;
    }

    ThemeManager::OperationResult ThemeManager::exportThemePack (const std::vector<std::string>& ids,
                                                                 const std::string& packName,
                                                                 const juce::File& destFile) const
    {
        OperationResult res;
        th::ThemePackDocument pack;
        pack.name = packName.empty() ? "Music Studio Looks Pack" : packName;
        std::set<std::string> usedIds;
        for (const auto& id : ids)
        {
            if (pack.themes.size() >= th::kMaxPackThemes)
                break;
            const auto entry = findEntry (id);
            if (! entry || entry->status != EntryStatus::ok)
                continue;
            auto copy = makePortableCopy (*entry);
            while (usedIds.count (copy.id) > 0)
                copy.id = th::generateUserThemeId();
            usedIds.insert (copy.id);
            pack.themes.push_back (std::move (copy));
        }
        if (pack.themes.empty())
        {
            res.message = "No valid Looks selected for pack export.";
            return res;
        }
        const auto json = th::serializeThemePackJson (pack);
        juce::String err;
        if (! atomicWriteVerified (destFile, json, [] (const std::string& s) {
                return th::parseThemePackJson (s).ok();
            }, err))
        {
            res.message = "Pack export failed: " + err;
            return res;
        }
        res.ok = true;
        res.message = "Exported " + juce::String (static_cast<int> (pack.themes.size())) + " Look(s) to " + destFile.getFileName() + ".";
        return res;
    }

    // ---------------------------------------------------------------------- Optional Publish Confirmed Look
    ThemeManager::OperationResult ThemeManager::setPublishConfig (bool enabled, const juce::File& exchangeFolder)
    {
        OperationResult res;
        if (enabled)
        {
            if (exchangeFolder == juce::File() || ! exchangeFolder.isDirectory())
            {
                res.message = "Choose an existing exchange folder outside the Themes folder.";
                return res;
            }
            if (isContainedInManagedDir (exchangeFolder, rootDir) || exchangeFolder == rootDir)
            {
                res.message = "Choose an exchange folder outside the scanned Themes folder.";
                return res;
            }
        }
        state.publishEnabled = enabled;
        state.publishFolder = exchangeFolder;
        state.lastPublishError.clear();

        if (appSettings != nullptr)
        {
            appSettings->setValue (setup::key::publishLookEnabled, enabled);
            appSettings->setValue (setup::key::publishLookFolder, enabled ? exchangeFolder.getFullPathName() : juce::String());
            appSettings->saveIfNeeded();
        }

        if (enabled)
        {
            res = publishConfirmedLookNow();
            listeners.call ([this] (Listener& l) { l.themeChanged (state); });
            return res;
        }

        listeners.call ([this] (Listener& l) { l.themeChanged (state); });
        res.ok = true;
        res.message = "Stopped publishing confirmed Look.";
        return res;
    }

    void ThemeManager::stopPublishing()
    {
        (void) setPublishConfig (false, juce::File());
    }

    ThemeManager::OperationResult ThemeManager::publishConfirmedLookNow()
    {
        OperationResult res;
        if (! state.publishEnabled || state.publishFolder == juce::File())
        {
            res.message = "Publishing is disabled.";
            return res;
        }
        // Previews & drafts are NEVER published!
        const auto confirmed = findEntry (state.activeId);
        if (! confirmed || confirmed->status != EntryStatus::ok)
        {
            res.message = "No valid confirmed Look to publish.";
            return res;
        }

        const auto snapFile = state.publishFolder.getChildFile ("current-look.json");
        std::int64_t nextGen = std::max<std::int64_t> (index.publishGeneration, state.lastPublishedGeneration) + 1;

        // Check existing snapshot for monotonic generation across concurrent/previous writers
        if (snapFile.existsAsFile())
        {
            bool tooLarge = false;
            const auto existing = readFileUtf8 (snapFile, th::kMaxLookBytes, tooLarge);
            if (! tooLarge)
            {
                const auto parsed = th::parseSnapshotJson (existing, "current-look.json");
                if (parsed.ok() && parsed.snapshot->generation >= nextGen)
                    nextGen = parsed.snapshot->generation + 1;
            }
        }

        th::CurrentLookSnapshot snap;
        snap.format = th::kSnapshotFormat;
        snap.schemaVersion = th::kSchemaVersion;
        snap.generation = nextGen;
        snap.theme = confirmed->theme;
        if (confirmed->origin == Origin::builtIn || th::isReservedFactoryId (snap.theme.id))
            snap.theme.id = th::deterministicFactoryCopyId (confirmed->id);

        const auto json = th::serializeSnapshotJson (snap);
        juce::String err;
        if (! atomicWriteVerified (snapFile, json, [nextGen] (const std::string& reread) {
                const auto parsed = th::parseSnapshotJson (reread);
                return parsed.ok() && parsed.snapshot->generation == nextGen;
            }, err))
        {
            // Failure leaves DAW selection and prior valid snapshot completely intact!
            state.lastPublishError = "Publish failed (previous snapshot kept): " + err;
            res.message = state.lastPublishError;
            listeners.call ([this] (Listener& l) { l.themeChanged (state); });
            return res;
        }

        index.publishGeneration = nextGen;
        state.lastPublishedGeneration = nextGen;
        state.lastPublishError.clear();
        (void) saveIndex();

        res.ok = true;
        res.id = snap.theme.id;
        res.message = "Published confirmed Look (generation " + juce::String (static_cast<juce::int64> (nextGen)) + ").";
        return res;
    }
}
