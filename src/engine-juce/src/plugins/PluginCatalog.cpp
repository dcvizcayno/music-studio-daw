#include "ms/engine/PluginCatalog.h"
#include "ms/engine/PluginPolicy.h"

#include <ms/core/Paths.h>
#include <ms/engine/HostedPlugin.h>

#include <algorithm>
#include <set>

namespace ms::engine
{
    namespace
    {
        constexpr const char* probeMarker = "MS-PLUGIN-PROBE ";

        juce::String text (const juce::var& o, const char* key, int maxLength = 300)
        {
            return o.getProperty (key, {}).toString().substring (0, maxLength);
        }

        juce::String utcNowIso8601()
        {
            return juce::Time::getCurrentTime().toISO8601 (true);
        }

        bool isUnderRoot (const juce::String& entryPath, const juce::File& root)
        {
            const juce::File f (entryPath);
            return f == root || f.isAChildOf (root);
        }
    }

    juce::String probeOutcomeToString (ProbeOutcome o)
    {
        switch (o)
        {
            case ProbeOutcome::ok:                  return "ok";
            case ProbeOutcome::crash:               return "crash";
            case ProbeOutcome::timeout:             return "timeout";
            case ProbeOutcome::validationError:     return "validationError";
            case ProbeOutcome::cancelled:           return "cancelled";
            case ProbeOutcome::scannerLaunchFailed: return "scannerLaunchFailed";
            case ProbeOutcome::unsupportedFormat:   return "unsupportedFormat";
        }
        return "validationError";
    }

    ProbeOutcome probeOutcomeFromString (const juce::String& s)
    {
        if (s == "ok")                  return ProbeOutcome::ok;
        if (s == "crash")               return ProbeOutcome::crash;
        if (s == "timeout")             return ProbeOutcome::timeout;
        if (s == "cancelled")           return ProbeOutcome::cancelled;
        if (s == "scannerLaunchFailed") return ProbeOutcome::scannerLaunchFailed;
        if (s == "unsupportedFormat")   return ProbeOutcome::unsupportedFormat;
        return ProbeOutcome::validationError;
    }

    std::vector<PlatformFormatCapability> platformFormatCapabilities()
    {
        std::vector<PlatformFormatCapability> list;
        list.push_back ({ "VST3", "*.vst3",
#if JUCE_PLUGINHOST_VST3
                          true,
#else
                          false,
#endif
                          false, "Standard folders scanned on Windows, macOS and Linux." });

        list.push_back ({ "CLAP", "*.clap", true, false,
                          "Native CLAP host with note expressions on Windows, macOS and Linux." });

        list.push_back ({ "AudioUnit", "*.component",
#if JUCE_PLUGINHOST_AU
                          true, false, "Hosted on macOS (system and user Components folders)."
#else
                          false, false, "Available on macOS only."
#endif
                        });

        list.push_back ({ "LV2", "*.lv2",
#if JUCE_PLUGINHOST_LV2
                          true, false,
 #if JUCE_LINUX
                          "Standard LV2 folders scanned automatically on Linux."
 #else
                          "Hosted via custom LV2 folders (standard folders auto-scanned on Linux)."
 #endif
#else
                          false, false, "Not compiled in this build."
#endif
                        });

        list.push_back ({ "AAX", "*.aaxplugin", false, true,
                          "AAX hosting unavailable. Detected for visibility only; never probed or executed." });
        return list;
    }

    // ------------------------------------------------------------------------- entry
    juce::var PluginEntry::toVar() const
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("path", path);
        o->setProperty ("name", name);
        if (vendor.isNotEmpty()) o->setProperty ("vendor", vendor);
        if (version.isNotEmpty()) o->setProperty ("version", version);
        o->setProperty ("format", format);
        if (stableId.isNotEmpty()) o->setProperty ("stableId", stableId);
        if (category.isNotEmpty()) o->setProperty ("category", category);
        if (lastScannedUtc.isNotEmpty()) o->setProperty ("lastScannedUtc", lastScannedUtc);
        o->setProperty ("instrument", isInstrument);
        o->setProperty ("editor", hasEditor);
        o->setProperty ("size", fileSize);
        o->setProperty ("modified", modified);
        o->setProperty ("outcome", probeOutcomeToString (outcome));
        if (! presentOnDisk) o->setProperty ("present", false);
        if (error.isNotEmpty()) o->setProperty ("error", error);
        return juce::var (o);
    }

    std::optional<PluginEntry> PluginEntry::fromVar (const juce::var& v)
    {
        if (! v.isObject())
            return std::nullopt;
        PluginEntry e;
        e.path = text (v, "path", 4096);
        e.name = text (v, "name", 200);
        if (e.path.isEmpty() || e.name.isEmpty())
            return std::nullopt;
        e.vendor = text (v, "vendor", 200);
        e.version = text (v, "version", 60);
        e.format = text (v, "format", 20);
        e.stableId = text (v, "stableId", 256);
        e.category = text (v, "category", 120);
        e.lastScannedUtc = text (v, "lastScannedUtc", 64);
        e.isInstrument = static_cast<bool> (v.getProperty ("instrument", false));
        e.hasEditor = static_cast<bool> (v.getProperty ("editor", false));
        e.fileSize = static_cast<juce::int64> (v.getProperty ("size", 0));
        e.modified = static_cast<juce::int64> (v.getProperty ("modified", 0));
        e.presentOnDisk = static_cast<bool> (v.getProperty ("present", true));
        e.error = text (v, "error", 600);
        const auto outcomeStr = text (v, "outcome", 40);
        if (outcomeStr.isNotEmpty())
            e.outcome = probeOutcomeFromString (outcomeStr);
        else
            e.outcome = e.error.isEmpty() ? ProbeOutcome::ok : ProbeOutcome::validationError;
        return e;
    }

    // ------------------------------------------------------------------------- files
    juce::Array<juce::File> standardPluginFolders()
    {
        juce::Array<juce::File> dirs;
        const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
#if JUCE_MAC
        for (const auto* sub : { "VST3", "CLAP", "Components" })
        {
            dirs.add (juce::File ("/Library/Audio/Plug-Ins").getChildFile (sub));
            dirs.add (home.getChildFile ("Library/Audio/Plug-Ins").getChildFile (sub));
        }
#elif JUCE_WINDOWS
        const auto common = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory).getChildFile ("Common Files");
        dirs.add (common.getChildFile ("VST3"));
        dirs.add (common.getChildFile ("CLAP"));
        const auto local = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
        dirs.add (local.getChildFile ("Programs/Common/VST3"));
        dirs.add (local.getChildFile ("Programs/Common/CLAP"));
#else
        for (const auto* sub : { ".vst3", ".clap", ".lv2" })
            dirs.add (home.getChildFile (sub));
        for (const auto* sys : { "/usr/lib/vst3", "/usr/local/lib/vst3", "/usr/lib/clap", "/usr/local/lib/clap", "/usr/lib/lv2", "/usr/local/lib/lv2" })
            dirs.add (juce::File (sys));
#endif
        return dirs;
    }

    juce::String pluginFormatOf (const juce::File& f)
    {
        if (f.hasFileExtension ("vst3")) return "VST3";
        if (f.hasFileExtension ("clap")) return "CLAP";
        if (f.hasFileExtension ("component")) return "AudioUnit";
        if (f.hasFileExtension ("lv2")) return "LV2";
        if (f.hasFileExtension ("aaxplugin")) return "AAX";
        return {};
    }

    bool isDetectedOnlyPluginFormat (const juce::File& f)
    {
        return f.hasFileExtension ("aaxplugin");
    }

    PluginEntry makeUnsupportedPluginEntry (const juce::File& file)
    {
        PluginEntry e;
        e.path = file.getFullPathName();
        e.name = file.getFileNameWithoutExtension();
        e.format = pluginFormatOf (file);
        if (e.format.isEmpty())
            e.format = "Unsupported";
        e.outcome = ProbeOutcome::unsupportedFormat;
        e.presentOnDisk = file.exists();
        e.lastScannedUtc = utcNowIso8601();
        PluginCatalog::stampOf (file, e.fileSize, e.modified);
        e.error = e.format == "AAX"
            ? "AAX hosting unavailable (detected only; never probed or executed)"
            : e.format + " hosting is unavailable on this system";
        return e;
    }

    ScanDiscoveryResult discoverPluginFiles (const juce::Array<juce::File>& folders, int maxFiles)
    {
        ScanDiscoveryResult result;
        std::set<juce::String> seen;   // normalized canonical paths
        const auto limit = std::max (1, maxFiles);
        for (const auto& dir : folders)
        {
            ScanRootStatus st;
            st.folder = dir;
            st.exists = dir.isDirectory();
            st.readable = st.exists && dir.hasReadAccess();
            result.roots.push_back (st);
            if (! st.readable)
                continue;

            for (const auto& entry : juce::RangedDirectoryIterator (dir, true, "*.vst3;*.clap;*.component;*.lv2;*.aaxplugin",
                                                                     juce::File::findFilesAndDirectories))
            {
                const auto f = entry.getFile();
                // Skip anything inside a bundle (a VST3 or AAX bundle holds nested files of its own).
                bool insideBundle = false;
                for (auto parent = f.getParentDirectory(); parent != dir && parent.getFullPathName().length() > dir.getFullPathName().length();
                     parent = parent.getParentDirectory())
                    if (pluginFormatOf (parent).isNotEmpty()) { insideBundle = true; break; }
                if (insideBundle)
                    continue;
                const auto canonical = normalizePluginPathKey (f.getLinkedTarget().getFullPathName());
                if (! seen.insert (canonical).second)
                    continue;
                if (static_cast<int> (result.files.size()) >= limit)
                {
                    result.truncated = true;
                    break;
                }
                result.files.push_back (f);
            }
            if (result.truncated)
                break;
        }
        std::sort (result.files.begin(), result.files.end(), [] (const auto& a, const auto& b)
                   { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });
        return result;
    }

    std::vector<juce::File> findPluginFiles (const juce::Array<juce::File>& folders, int maxFiles)
    {
        return discoverPluginFiles (folders, maxFiles).files;
    }

    // ------------------------------------------------------------------------- probing
    PluginEntry probePluginHere (const juce::File& file)
    {
        if (isDetectedOnlyPluginFormat (file))
            return makeUnsupportedPluginEntry (file);

        PluginEntry e;
        e.path = file.getFullPathName();
        e.name = file.getFileNameWithoutExtension();
        e.format = pluginFormatOf (file);
        e.lastScannedUtc = utcNowIso8601();
        e.presentOnDisk = file.exists();
        PluginCatalog::stampOf (file, e.fileSize, e.modified);

        std::string error;
        auto plugin = loadPluginFile (core::pathFromUtf8 (file.getFullPathName().toStdString()), 48000.0, 512, error);
        if (plugin == nullptr)
        {
            e.outcome = ProbeOutcome::validationError;
            e.error = juce::String::fromUTF8 (error.empty() ? "could not be loaded" : error.c_str());
            return e;
        }
        const auto info = plugin->info();
        if (! info.name.empty()) e.name = juce::String::fromUTF8 (info.name.c_str());
        e.vendor = juce::String::fromUTF8 (info.vendor.c_str());
        e.version = juce::String::fromUTF8 (info.version.c_str());
        if (! info.format.empty()) e.format = juce::String::fromUTF8 (info.format.c_str());
        e.stableId = juce::String::fromUTF8 (info.stableId.c_str());
        e.category = juce::String::fromUTF8 (info.category.c_str());
        e.isInstrument = info.isInstrument;
        e.hasEditor = info.hasEditor;
        e.outcome = ProbeOutcome::ok;
        return e;
    }

    juce::String probeAnswer (const PluginEntry& e)
    {
        return probeMarker + juce::JSON::toString (e.toVar(), true);
    }

    PluginEntry probePluginInChild (const juce::StringArray& command, const juce::File& plugin, int timeoutMs)
    {
        if (isDetectedOnlyPluginFormat (plugin))
            return makeUnsupportedPluginEntry (plugin);

        PluginEntry failed;
        failed.path = plugin.getFullPathName();
        failed.name = plugin.getFileNameWithoutExtension();
        failed.format = pluginFormatOf (plugin);
        failed.lastScannedUtc = utcNowIso8601();
        failed.presentOnDisk = plugin.exists();
        PluginCatalog::stampOf (plugin, failed.fileSize, failed.modified);

        // The child writes its answer to a file of ours: stdout is unreliable for GUI apps on
        // Windows, and plugins print their own chatter there.
        juce::TemporaryFile answer ("probe.json");
        auto args = command;
        args.add ("--probe-out");
        args.add (answer.getFile().getFullPathName());

        juce::ChildProcess child;
        const bool missingExe = args.isEmpty()
                             || (juce::File::isAbsolutePath (args[0]) && ! juce::File (args[0]).existsAsFile());
        if (missingExe || ! child.start (args, 0))
        {
            failed.outcome = ProbeOutcome::scannerLaunchFailed;
            failed.error = "the scanner could not start";
            return failed;
        }
        const auto deadline = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (timeoutMs);
        while (child.isRunning())
        {
            if (juce::Thread::currentThreadShouldExit())
            {
                child.kill();
                failed.outcome = ProbeOutcome::cancelled;
                failed.error = "the scan was stopped";
                return failed;
            }
            if (juce::Time::getMillisecondCounter() > deadline)
            {
                child.kill();
                failed.outcome = ProbeOutcome::timeout;
                failed.error = "it did not answer within " + juce::String (std::max (1, timeoutMs / 1000)) + " seconds";
                return failed;
            }
            juce::Thread::sleep (10);
        }

        const auto file = answer.getFile();
        if (file.existsAsFile() && file.getSize() < 64 * 1024)
        {
            const auto line = file.loadFileAsString().trim();
            if (line.startsWith (probeMarker))
                if (auto e = PluginEntry::fromVar (juce::JSON::parse (line.fromFirstOccurrenceOf (probeMarker, false, false))))
                {
                    e->path = failed.path;   // trust our own path and stamp, not the child's
                    e->fileSize = failed.fileSize;
                    e->modified = failed.modified;
                    e->presentOnDisk = failed.presentOnDisk;
                    if (e->lastScannedUtc.isEmpty())
                        e->lastScannedUtc = failed.lastScannedUtc;
                    return *e;
                }
        }
        // No answer: distinguish POSIX exec failure (126/127) from a real plugin crash.
        const auto code = child.getExitCode();
#if ! JUCE_WINDOWS
        if (code == 126 || code == 127)
        {
            failed.outcome = ProbeOutcome::scannerLaunchFailed;
            failed.error = "the scanner could not start (exit code " + juce::String (static_cast<int> (code)) + ")";
            return failed;
        }
#endif
        failed.outcome = ProbeOutcome::crash;
        failed.error = "it crashed or quit while loading" + (code != 0 ? " (exit code " + juce::String (static_cast<int> (code)) + ")" : juce::String());
        return failed;
    }

    // ------------------------------------------------------------------------- catalog
    void PluginCatalog::stampOf (const juce::File& f, juce::int64& size, juce::int64& modified)
    {
        size = f.isDirectory() ? 0 : f.getSize();
        modified = f.getLastModificationTime().toMilliseconds();
        if (f.isDirectory())   // a bundle: the newest of its top-level entries, so a reinstall shows
            for (const auto& child : juce::RangedDirectoryIterator (f, false, "*", juce::File::findFilesAndDirectories))
                modified = std::max (modified, child.getModificationTime().toMilliseconds());
    }

    const PluginEntry* PluginCatalog::find (const juce::String& path) const
    {
        const auto key = normalizePluginPathKey (path);
        for (const auto& e : list)
            if (e.path == path || (key.isNotEmpty() && normalizePluginPathKey (e.path) == key))
                return &e;
        return nullptr;
    }

    bool PluginCatalog::needsProbe (const juce::File& file) const
    {
        const auto* e = find (file.getFullPathName());
        if (e == nullptr)
            return true;
        if (! e->presentOnDisk)
            return true;
        if (e->outcome == ProbeOutcome::cancelled || e->outcome == ProbeOutcome::scannerLaunchFailed)
            return true;
        juce::int64 size = 0, modified = 0;
        stampOf (file, size, modified);
        return size != e->fileSize || modified != e->modified;
    }

    void PluginCatalog::put (PluginEntry e)
    {
        const auto key = normalizePluginPathKey (e.path);
        for (auto& existing : list)
            if (existing.path == e.path || (key.isNotEmpty() && normalizePluginPathKey (existing.path) == key))
            {
                existing = std::move (e);
                return;
            }
        list.push_back (std::move (e));
        std::sort (list.begin(), list.end(), [] (const auto& a, const auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    }

    bool PluginCatalog::removeEntry (const juce::String& path)
    {
        const auto key = normalizePluginPathKey (path);
        if (key.isEmpty())
            return false;
        const auto before = list.size();
        list.erase (std::remove_if (list.begin(), list.end(), [&key, &path] (const PluginEntry& e)
                                    { return e.path == path || normalizePluginPathKey (e.path) == key; }), list.end());
        return list.size() != before;
    }

    bool PluginCatalog::setPresentOnDisk (const juce::String& path, bool present)
    {
        const auto key = normalizePluginPathKey (path);
        if (key.isEmpty())
            return false;
        for (auto& existing : list)
            if (existing.path == path || normalizePluginPathKey (existing.path) == key)
            {
                if (existing.presentOnDisk == present)
                    return false;
                existing.presentOnDisk = present;
                return true;
            }
        return false;
    }

    int PluginCatalog::keepOnly (const std::vector<juce::File>& present)
    {
        std::set<juce::String> paths;
        for (const auto& f : present)
            paths.insert (normalizePluginPathKey (f.getFullPathName()));
        const auto before = list.size();
        list.erase (std::remove_if (list.begin(), list.end(), [&paths] (const PluginEntry& e)
                                    { return paths.count (normalizePluginPathKey (e.path)) == 0; }), list.end());
        return static_cast<int> (before - list.size());
    }

    int PluginCatalog::reconcilePresence (const ScanDiscoveryResult& discovery, bool partialRootsOnly)
    {
        std::set<juce::String> presentKeys;
        for (const auto& f : discovery.files)
            presentKeys.insert (normalizePluginPathKey (f.getFullPathName()));

        int changed = 0;
        for (auto& e : list)
        {
            const auto key = normalizePluginPathKey (e.path);
            if (presentKeys.count (key) > 0)
            {
                if (! e.presentOnDisk)
                {
                    e.presentOnDisk = true;
                    ++changed;
                }
                continue;
            }

            // Never mark entries missing if discovery hit its max-files cap.
            if (discovery.truncated)
                continue;

            bool underAnyScannedRoot = false;
            bool underOfflineRoot = false;
            for (const auto& r : discovery.roots)
                if (isUnderRoot (e.path, r.folder))
                {
                    underAnyScannedRoot = true;
                    if (! r.exists || ! r.readable)
                        underOfflineRoot = true;
                }

            if (partialRootsOnly && ! underAnyScannedRoot)
                continue;

            // Mark absent files as missing (preserving metadata/policy/stars) whether the
            // file was removed from a connected folder or its root drive is currently offline.
            if (underAnyScannedRoot || ! partialRootsOnly || underOfflineRoot)
            {
                if (e.presentOnDisk)
                {
                    e.presentOnDisk = false;
                    ++changed;
                }
            }
        }
        return changed;
    }

    std::vector<const PluginEntry*> PluginCatalog::search (const juce::String& text, std::optional<bool> instruments, bool includeFailed) const
    {
        juce::StringArray words;
        words.addTokens (text.toLowerCase(), " ", "\"");
        words.removeEmptyStrings();
        std::vector<const PluginEntry*> out;
        for (const auto& e : list)
        {
            if (! includeFailed && ! e.usable()) continue;
            if (instruments && e.usable() && e.isInstrument != *instruments) continue;
            const auto statusWord = e.isUnsupportedFormat() ? juce::String ("unsupported")
                                  : ! e.presentOnDisk       ? juce::String ("missing")
                                  : e.usable()              ? e.kindName()
                                                            : juce::String ("failed");
            const auto hay = (e.name + " " + e.vendor + " " + e.format + " " + e.category + " " + statusWord
                              + " " + juce::File (e.path).getFileName()).toLowerCase();
            if (std::all_of (words.begin(), words.end(), [&hay] (const juce::String& w) { return hay.contains (w); }))
                out.push_back (&e);
        }
        std::stable_partition (out.begin(), out.end(), [] (const PluginEntry* e) { return e->usable(); });
        return out;
    }

    const PluginEntry* PluginCatalog::resolve (const juce::String& nameOrPath, std::optional<bool> instruments) const
    {
        const auto wanted = nameOrPath.trim();
        if (wanted.isEmpty()) return nullptr;
        const auto fits = [&instruments] (const PluginEntry& e) { return e.usable() && (! instruments || e.isInstrument == *instruments); };
        const auto wantedKey = normalizePluginPathKey (wanted);
        for (const auto& e : list)
            if (fits (e) && (e.path == wanted || normalizePluginPathKey (e.path) == wantedKey)) return &e;
        for (const auto& e : list)
            if (fits (e) && e.name.equalsIgnoreCase (wanted)) return &e;
        const PluginEntry* only = nullptr;
        for (const auto& e : list)
            if (fits (e) && e.name.startsWithIgnoreCase (wanted))
            {
                if (only != nullptr) return nullptr;   // ambiguous
                only = &e;
            }
        return only;
    }

    juce::Result PluginCatalog::load (const juce::File& cache)
    {
        list.clear();
        if (! cache.existsAsFile())
            return juce::Result::ok();
        if (cache.getSize() > 16 * 1024 * 1024)
            return juce::Result::fail ("the plugin cache is too large; it will be rebuilt");
        const auto root = juce::JSON::parse (cache.loadFileAsString());
        if (! root.isObject() || static_cast<int> (root.getProperty ("version", 0)) != fileVersion)
            return juce::Result::fail ("the plugin cache is from another version; it will be rebuilt");
        if (const auto* items = root["plugins"].getArray())
            for (const auto& v : *items)
                if (auto e = PluginEntry::fromVar (v))
                    if (find (e->path) == nullptr)   // never keep duplicates
                        list.push_back (std::move (*e));
        std::sort (list.begin(), list.end(), [] (const auto& a, const auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
        return juce::Result::ok();
    }

    juce::Result PluginCatalog::save (const juce::File& cache) const
    {
        juce::Array<juce::var> items;
        for (const auto& e : list)
            items.add (e.toVar());
        auto* root = new juce::DynamicObject();
        root->setProperty ("version", fileVersion);
        root->setProperty ("plugins", items);
        if (! cache.getParentDirectory().createDirectory())
            return juce::Result::fail ("could not create " + cache.getParentDirectory().getFullPathName());
        juce::TemporaryFile temp (cache);
        if (! temp.getFile().replaceWithText (juce::JSON::toString (juce::var (root))) || ! temp.overwriteTargetFileWithTemporary())
            return juce::Result::fail ("could not write " + cache.getFullPathName());
        return juce::Result::ok();
    }

    juce::File PluginCatalog::defaultCacheFile()
    {
#if JUCE_MAC
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support");
#else
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#endif
        return base.getChildFile ("Music Studio").getChildFile ("plugin-cache.json");
    }

    // ------------------------------------------------------------------------- scanner
    PluginScanner::PluginScanner (juce::Array<juce::File> f, PluginCatalog k, bool a, Probe p, Callbacks c)
        : juce::Thread ("Plugin scan"), folders (std::move (f)), known (std::move (k)), all (a), probe (std::move (p)),
          callbacks (std::make_shared<Callbacks> (std::move (c)))
    {
    }

    PluginScanner::~PluginScanner()
    {
        alive->store (false);
        signalThreadShouldExit();
        stopThread (10000);   // a probe in flight kills its child when asked to stop
    }

    void PluginScanner::run()
    {
        const auto post = [this] (std::function<void (Callbacks&)> fn)
        {
            juce::MessageManager::callAsync ([flag = alive, cbs = callbacks, fn = std::move (fn)]
            {
                if (flag->load()) fn (*cbs);
            });
        };

        auto discovery = discoverPluginFiles (folders);
        std::vector<juce::File> todo;
        for (const auto& f : discovery.files)
            if (all || known.needsProbe (f))
                todo.push_back (f);

        const auto total = static_cast<int> (todo.size());
        for (int i = 0; i < total; ++i)
        {
            if (threadShouldExit())
            {
                post ([discovery] (Callbacks& c)
                {
                    if (c.finishedDetailed) c.finishedDetailed (discovery, true);
                    if (c.finished) c.finished (discovery.files, true);
                });
                return;
            }
            const auto file = todo[static_cast<size_t> (i)];
            post ([i, total, name = file.getFileName()] (Callbacks& c) { if (c.progress) c.progress (i, total, name); });
            auto entry = isDetectedOnlyPluginFormat (file) ? makeUnsupportedPluginEntry (file) : probe (file);
            if (entry.outcome == ProbeOutcome::cancelled || threadShouldExit())
            {
                post ([discovery] (Callbacks& c)
                {
                    if (c.finishedDetailed) c.finishedDetailed (discovery, true);
                    if (c.finished) c.finished (discovery.files, true);
                });
                return;
            }
            post ([entry] (Callbacks& c) { if (c.found) c.found (entry); });
        }
        post ([discovery] (Callbacks& c)
        {
            if (c.finishedDetailed) c.finishedDetailed (discovery, false);
            if (c.finished) c.finished (discovery.files, false);
        });
    }
}
