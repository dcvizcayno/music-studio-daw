#include "ms/engine/PluginPolicy.h"

#include <algorithm>

namespace ms::engine
{
    namespace
    {
        juce::String utcNowIso8601()
        {
            return juce::Time::getCurrentTime().toISO8601 (true);
        }

        juce::String cleanCollectionName (const juce::String& name)
        {
            return name.trim().substring (0, 64);
        }
    }

    juce::String quarantineReasonToString (QuarantineReason r)
    {
        switch (r)
        {
            case QuarantineReason::none:                    return {};
            case QuarantineReason::probeCrash:              return "probeCrash";
            case QuarantineReason::probeTimeout:            return "probeTimeout";
            case QuarantineReason::hostCrashOnLoad:         return "hostCrashOnLoad";
            case QuarantineReason::hostCrashOnStateRestore: return "hostCrashOnStateRestore";
            case QuarantineReason::hostCrashOnPrepare:      return "hostCrashOnPrepare";
            case QuarantineReason::hostCrashOnEditor:       return "hostCrashOnEditor";
            case QuarantineReason::sandboxCrash:            return "sandboxCrash";
            case QuarantineReason::manual:                  return "manual";
        }
        return {};
    }

    QuarantineReason quarantineReasonFromString (const juce::String& s)
    {
        if (s == "probeCrash")              return QuarantineReason::probeCrash;
        if (s == "probeTimeout")            return QuarantineReason::probeTimeout;
        if (s == "hostCrashOnLoad")         return QuarantineReason::hostCrashOnLoad;
        if (s == "hostCrashOnStateRestore") return QuarantineReason::hostCrashOnStateRestore;
        if (s == "hostCrashOnPrepare")      return QuarantineReason::hostCrashOnPrepare;
        if (s == "hostCrashOnEditor")       return QuarantineReason::hostCrashOnEditor;
        if (s == "sandboxCrash")            return QuarantineReason::sandboxCrash;
        if (s == "manual")                  return QuarantineReason::manual;
        return QuarantineReason::none;
    }

    juce::String quarantineReasonLabel (QuarantineReason r)
    {
        switch (r)
        {
            case QuarantineReason::none:                    return {};
            case QuarantineReason::probeCrash:              return "Crashed during isolated scan";
            case QuarantineReason::probeTimeout:            return "Timed out during isolated scan";
            case QuarantineReason::hostCrashOnLoad:         return "Crashed Mr Music Studio while loading";
            case QuarantineReason::hostCrashOnStateRestore: return "Crashed Mr Music Studio while restoring settings";
            case QuarantineReason::hostCrashOnPrepare:      return "Crashed Mr Music Studio while preparing audio";
            case QuarantineReason::hostCrashOnEditor:       return "Crashed Mr Music Studio while opening its editor";
            case QuarantineReason::sandboxCrash:            return "Crashed or timed out in isolated sandbox worker";
            case QuarantineReason::manual:                  return "Quarantined manually";
        }
        return {};
    }

    juce::String normalizePluginPathKey (const juce::String& path)
    {
        auto trimmed = path.trim();
        if (trimmed.isEmpty())
            return {};
        // Normalize separators and drop trailing slashes on bundle paths.
        const juce::File f (trimmed);
        auto full = f.getFullPathName();
        while (full.length() > 3 && (full.endsWithChar ('/') || full.endsWithChar ('\\')))
            full = full.dropLastCharacters (1);
#if JUCE_WINDOWS
        full = full.toLowerCase();
#endif
        return full;
    }

    std::string normalizePluginPathKeyUtf8 (const std::string& path)
    {
        return normalizePluginPathKey (juce::String::fromUTF8 (path.c_str())).toStdString();
    }

    // ------------------------------------------------------------------------- PluginLoadPolicy
    bool PluginLoadPolicy::isBlocked (const std::string& pluginPath) const
    {
        if (skipAllThirdParty)
            return true;
        const auto key = normalizePluginPathKeyUtf8 (pluginPath);
        return ! key.empty() && blockedKeys.count (key) > 0;
    }

    std::string PluginLoadPolicy::blockReason (const std::string& pluginPath) const
    {
        const auto key = normalizePluginPathKeyUtf8 (pluginPath);
        if (const auto it = blockedReasons.find (key); it != blockedReasons.end())
            return it->second;
        if (skipAllThirdParty)
            return "skipped in Safe Recovery Mode";
        return {};
    }

    // ------------------------------------------------------------------------- PluginPolicy
    juce::String PluginPolicy::resolveKey (const juce::String& path, const juce::String& stableId) const
    {
        const auto key = normalizePluginPathKey (path);
        if (key.isNotEmpty() && map.find (key) != map.end())
            return key;
        if (stableId.isNotEmpty())
        {
            for (const auto& [k, entry] : map)
                if (entry.stableId.isNotEmpty() && entry.stableId == stableId)
                    return k;
        }
        return key;
    }

    const PluginPolicyEntry* PluginPolicy::find (const juce::String& path, const juce::String& stableId) const
    {
        const auto key = resolveKey (path, stableId);
        const auto it = map.find (key);
        return it != map.end() ? &it->second : nullptr;
    }

    PluginPolicyEntry PluginPolicy::entryFor (const juce::String& path, const juce::String& stableId) const
    {
        if (const auto* e = find (path, stableId))
            return *e;
        PluginPolicyEntry empty;
        empty.path = path;
        empty.stableId = stableId;
        return empty;
    }

    bool PluginPolicy::isHidden (const juce::String& path, const juce::String& stableId) const
    {
        const auto* e = find (path, stableId);
        return e != nullptr && e->hidden;
    }

    bool PluginPolicy::isDisabled (const juce::String& path, const juce::String& stableId) const
    {
        const auto* e = find (path, stableId);
        return e != nullptr && e->disabled;
    }

    bool PluginPolicy::isQuarantined (const juce::String& path, const juce::String& stableId) const
    {
        const auto* e = find (path, stableId);
        return e != nullptr && e->quarantined;
    }

    bool PluginPolicy::isBlockedFromLoading (const juce::String& path, const juce::String& stableId) const
    {
        const auto* e = find (path, stableId);
        return e != nullptr && (e->disabled || e->quarantined);
    }

    bool PluginPolicy::isVisibleInPickers (const juce::String& path, const juce::String& stableId) const
    {
        const auto* e = find (path, stableId);
        return e == nullptr || (! e->hidden && ! e->disabled && ! e->quarantined);
    }

    juce::StringArray PluginPolicy::collectionsOf (const juce::String& path, const juce::String& stableId) const
    {
        const auto* e = find (path, stableId);
        return e != nullptr ? e->collections : juce::StringArray();
    }

    int PluginPolicy::quarantinedCount() const noexcept
    {
        int n = 0;
        for (const auto& [k, e] : map)
            if (e.quarantined && ! e.removedFromCatalog)
                ++n;
        return n;
    }

    bool PluginPolicy::isRemovedFromCatalog (const juce::String& path, const juce::String& stableId) const
    {
        const auto* e = find (path, stableId);
        return e != nullptr && e->removedFromCatalog;
    }

    PluginPolicyEntry& PluginPolicy::ensureEntry (const juce::String& path, const juce::String& stableId)
    {
        const auto key = resolveKey (path, stableId);
        auto& slot = map[key];
        if (slot.path.isEmpty() && path.isNotEmpty())
            slot.path = path;
        if (stableId.isNotEmpty())
            slot.stableId = stableId;
        return slot;
    }

    void PluginPolicy::pruneIfDefault (const juce::String& key)
    {
        const auto it = map.find (key);
        if (it != map.end() && it->second.isDefault())
            map.erase (it);
    }

    bool PluginPolicy::setHidden (const juce::String& path, bool on, const juce::String& stableId)
    {
        const auto key = resolveKey (path, stableId);
        if (key.isEmpty())
            return false;
        auto& e = ensureEntry (path, stableId);
        if (e.hidden == on)
            return false;
        e.hidden = on;
        pruneIfDefault (key);
        return true;
    }

    bool PluginPolicy::setDisabled (const juce::String& path, bool on, const juce::String& stableId)
    {
        const auto key = resolveKey (path, stableId);
        if (key.isEmpty())
            return false;
        auto& e = ensureEntry (path, stableId);
        if (e.disabled == on)
            return false;
        e.disabled = on;
        pruneIfDefault (key);
        return true;
    }

    bool PluginPolicy::quarantine (const juce::String& path, QuarantineReason reason, const juce::String& detail,
                                   const juce::String& stableId, juce::int64 mtime, juce::int64 size)
    {
        const auto key = resolveKey (path, stableId);
        if (key.isEmpty())
            return false;
        auto& e = ensureEntry (path, stableId);
        e.quarantined = true;
        e.quarantineReason = reason == QuarantineReason::none ? QuarantineReason::manual : reason;
        e.quarantineDetail = detail.substring (0, 600);
        e.quarantinedAtUtc = utcNowIso8601();
        if (mtime != 0) e.quarantinedMtime = mtime;
        if (size != 0)  e.quarantinedSize = size;
        return true;
    }

    bool PluginPolicy::clearQuarantine (const juce::String& path, const juce::String& stableId)
    {
        const auto key = resolveKey (path, stableId);
        const auto it = map.find (key);
        if (it == map.end() || ! it->second.quarantined)
            return false;
        it->second.quarantined = false;
        it->second.quarantineReason = QuarantineReason::none;
        it->second.quarantineDetail.clear();
        it->second.quarantinedAtUtc.clear();
        it->second.quarantinedMtime = 0;
        it->second.quarantinedSize = 0;
        pruneIfDefault (key);
        return true;
    }

    bool PluginPolicy::setRemovedFromCatalog (const juce::String& path, bool removed, const juce::String& stableId)
    {
        const auto key = resolveKey (path, stableId);
        if (key.isEmpty())
            return false;
        if (! removed)
        {
            const auto it = map.find (key);
            if (it == map.end() || ! it->second.removedFromCatalog)
                return false;
            it->second.removedFromCatalog = false;
            pruneIfDefault (key);
            return true;
        }
        auto& e = ensureEntry (path, stableId);
        if (e.removedFromCatalog)
            return false;
        e.removedFromCatalog = true;
        return true;
    }

    void PluginPolicy::recordRemoval (PluginRemovalRecord record)
    {
        if (record.timestampUtc.isEmpty())
            record.timestampUtc = utcNowIso8601();
        record.detail = record.detail.substring (0, 600);
        history.insert (history.begin(), std::move (record));
        if (history.size() > maxRemovalHistory)
            history.resize (maxRemovalHistory);
    }

    bool PluginPolicy::addCollection (const juce::String& raw)
    {
        const auto name = cleanCollectionName (raw);
        if (name.isEmpty() || collections.contains (name, true))
            return false;
        collections.add (name);
        collections.sortNatural();
        return true;
    }

    bool PluginPolicy::renameCollection (const juce::String& oldRaw, const juce::String& newRaw)
    {
        const auto oldName = cleanCollectionName (oldRaw);
        const auto newName = cleanCollectionName (newRaw);
        if (oldName.isEmpty() || newName.isEmpty() || oldName.equalsIgnoreCase (newName))
            return false;
        const auto idx = collections.indexOf (oldName, true);
        if (idx < 0 || collections.contains (newName, true))
            return false;
        collections.set (idx, newName);
        collections.sortNatural();
        for (auto& [k, e] : map)
            if (const auto pos = e.collections.indexOf (oldName, true); pos >= 0)
            {
                e.collections.set (pos, newName);
                e.collections.sortNatural();
            }
        return true;
    }

    bool PluginPolicy::removeCollection (const juce::String& raw)
    {
        const auto name = cleanCollectionName (raw);
        const auto idx = collections.indexOf (name, true);
        if (idx < 0)
            return false;
        collections.remove (idx);
        std::vector<juce::String> toPrune;
        for (auto& [k, e] : map)
        {
            e.collections.removeString (name, true);
            if (e.isDefault())
                toPrune.push_back (k);
        }
        for (const auto& k : toPrune)
            map.erase (k);
        return true;
    }

    bool PluginPolicy::setInCollection (const juce::String& path, const juce::String& rawName, bool on, const juce::String& stableId)
    {
        const auto name = cleanCollectionName (rawName);
        const auto key = resolveKey (path, stableId);
        if (name.isEmpty() || key.isEmpty())
            return false;
        if (on && ! collections.contains (name, true))
            addCollection (name);
        auto& e = ensureEntry (path, stableId);
        const bool had = e.collections.contains (name, true);
        if (on == had)
            return false;
        if (on)
        {
            e.collections.add (name);
            e.collections.sortNatural();
        }
        else
        {
            e.collections.removeString (name, true);
            pruneIfDefault (key);
        }
        return true;
    }

    bool PluginPolicy::setCollections (const juce::String& path, const juce::StringArray& names, const juce::String& stableId)
    {
        const auto key = resolveKey (path, stableId);
        if (key.isEmpty())
            return false;
        juce::StringArray cleaned;
        for (const auto& n : names)
        {
            const auto c = cleanCollectionName (n);
            if (c.isNotEmpty() && ! cleaned.contains (c, true))
            {
                if (! collections.contains (c, true))
                    addCollection (c);
                cleaned.add (c);
            }
        }
        cleaned.sortNatural();
        auto& e = ensureEntry (path, stableId);
        if (e.collections == cleaned)
            return false;
        e.collections = std::move (cleaned);
        pruneIfDefault (key);
        return true;
    }

    PluginLoadPolicy PluginPolicy::makeLoadPolicy (bool skipAllThirdParty, const std::string& songName) const
    {
        PluginLoadPolicy out;
        out.skipAllThirdParty = skipAllThirdParty;
        out.sandboxThirdParty = sandboxThirdParty;
        out.songName = songName;
        for (const auto& [k, e] : map)
        {
            if (e.quarantined || e.disabled)
            {
                const auto utf8Key = k.toStdString();
                out.blockedKeys.insert (utf8Key);
                out.blockedReasons[utf8Key] = e.quarantined ? "quarantined" : "disabled";
            }
        }
        return out;
    }

    juce::var PluginPolicy::toVar() const
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("version", fileVersion);
        root->setProperty ("sandboxThirdParty", sandboxThirdParty);
        juce::Array<juce::var> colArr;
        for (const auto& c : collections)
            colArr.add (c);
        root->setProperty ("collections", colArr);

        auto* pluginsObj = new juce::DynamicObject();
        for (const auto& [k, e] : map)
        {
            if (e.isDefault())
                continue;
            auto* o = new juce::DynamicObject();
            o->setProperty ("path", e.path.isNotEmpty() ? e.path : k);
            if (e.stableId.isNotEmpty()) o->setProperty ("stableId", e.stableId);
            if (e.hidden) o->setProperty ("hidden", true);
            if (e.disabled) o->setProperty ("disabled", true);
            if (e.quarantined)
            {
                o->setProperty ("quarantined", true);
                o->setProperty ("quarantineReason", quarantineReasonToString (e.quarantineReason));
                if (e.quarantineDetail.isNotEmpty()) o->setProperty ("quarantineDetail", e.quarantineDetail);
                if (e.quarantinedAtUtc.isNotEmpty()) o->setProperty ("quarantinedAtUtc", e.quarantinedAtUtc);
                if (e.quarantinedMtime != 0) o->setProperty ("quarantinedMtime", e.quarantinedMtime);
                if (e.quarantinedSize != 0) o->setProperty ("quarantinedSize", e.quarantinedSize);
            }
            if (e.removedFromCatalog)
                o->setProperty ("removedFromCatalog", true);
            if (! e.collections.isEmpty())
            {
                juce::Array<juce::var> arr;
                for (const auto& c : e.collections)
                    arr.add (c);
                o->setProperty ("collections", arr);
            }
            pluginsObj->setProperty (juce::Identifier (k), juce::var (o));
        }
        root->setProperty ("plugins", juce::var (pluginsObj));

        if (! history.empty())
        {
            juce::Array<juce::var> histArr;
            for (const auto& rec : history)
            {
                auto* h = new juce::DynamicObject();
                h->setProperty ("timestampUtc", rec.timestampUtc);
                h->setProperty ("action", rec.action);
                h->setProperty ("path", rec.path);
                h->setProperty ("name", rec.name);
                if (rec.vendor.isNotEmpty())   h->setProperty ("vendor", rec.vendor);
                if (rec.format.isNotEmpty())   h->setProperty ("format", rec.format);
                if (rec.stableId.isNotEmpty()) h->setProperty ("stableId", rec.stableId);
                h->setProperty ("result", rec.result);
                if (rec.detail.isNotEmpty())   h->setProperty ("detail", rec.detail);
                histArr.add (juce::var (h));
            }
            root->setProperty ("removalHistory", histArr);
        }
        return juce::var (root);
    }

    PluginPolicy PluginPolicy::fromVar (const juce::var& v)
    {
        PluginPolicy p;
        if (! v.isObject())
            return p;
        p.sandboxThirdParty = static_cast<bool> (v.getProperty ("sandboxThirdParty", false));
        if (const auto* cols = v["collections"].getArray())
            for (const auto& c : *cols)
                if (c.isString())
                    p.addCollection (c.toString());

        if (const auto* obj = v["plugins"].getDynamicObject())
        {
            for (const auto& prop : obj->getProperties())
            {
                if (! prop.value.isObject())
                    continue;
                PluginPolicyEntry e;
                e.path = prop.value.getProperty ("path", prop.name.toString()).toString().substring (0, 4096);
                const auto key = normalizePluginPathKey (e.path.isNotEmpty() ? e.path : prop.name.toString());
                if (key.isEmpty())
                    continue;
                e.stableId = prop.value.getProperty ("stableId", {}).toString().substring (0, 256);
                e.hidden = static_cast<bool> (prop.value.getProperty ("hidden", false));
                e.disabled = static_cast<bool> (prop.value.getProperty ("disabled", false));
                e.quarantined = static_cast<bool> (prop.value.getProperty ("quarantined", false));
                e.quarantineReason = quarantineReasonFromString (prop.value.getProperty ("quarantineReason", {}).toString());
                if (e.quarantined && e.quarantineReason == QuarantineReason::none)
                    e.quarantineReason = QuarantineReason::manual;
                e.quarantineDetail = prop.value.getProperty ("quarantineDetail", {}).toString().substring (0, 600);
                e.quarantinedAtUtc = prop.value.getProperty ("quarantinedAtUtc", {}).toString().substring (0, 64);
                e.quarantinedMtime = static_cast<juce::int64> (prop.value.getProperty ("quarantinedMtime", 0));
                e.quarantinedSize = static_cast<juce::int64> (prop.value.getProperty ("quarantinedSize", 0));
                e.removedFromCatalog = static_cast<bool> (prop.value.getProperty ("removedFromCatalog", false));
                if (const auto* arr = prop.value.getProperty ("collections", {}).getArray())
                    for (const auto& item : *arr)
                        if (item.isString())
                        {
                            const auto c = cleanCollectionName (item.toString());
                            if (c.isNotEmpty() && ! e.collections.contains (c, true))
                            {
                                e.collections.add (c);
                                p.addCollection (c);
                            }
                        }
                e.collections.sortNatural();
                if (! e.isDefault())
                    p.map[key] = std::move (e);
            }
        }

        if (const auto* hist = v["removalHistory"].getArray())
        {
            for (const auto& item : *hist)
            {
                if (! item.isObject())
                    continue;
                PluginRemovalRecord rec;
                rec.timestampUtc = item.getProperty ("timestampUtc", {}).toString().substring (0, 64);
                rec.action = item.getProperty ("action", {}).toString().substring (0, 32);
                rec.path = item.getProperty ("path", {}).toString().substring (0, 4096);
                rec.name = item.getProperty ("name", {}).toString().substring (0, 256);
                rec.vendor = item.getProperty ("vendor", {}).toString().substring (0, 256);
                rec.format = item.getProperty ("format", {}).toString().substring (0, 64);
                rec.stableId = item.getProperty ("stableId", {}).toString().substring (0, 256);
                rec.result = item.getProperty ("result", {}).toString().substring (0, 64);
                rec.detail = item.getProperty ("detail", {}).toString().substring (0, 600);
                if (rec.action.isNotEmpty() && rec.path.isNotEmpty())
                    p.history.push_back (std::move (rec));
                if (p.history.size() >= maxRemovalHistory)
                    break;
            }
        }
        return p;
    }

    juce::Result PluginPolicy::load (const juce::File& file)
    {
        sandboxThirdParty = false;
        collections.clear();
        map.clear();
        history.clear();
        if (! file.existsAsFile())
            return juce::Result::ok();
        if (file.getSize() > 16 * 1024 * 1024)
            return juce::Result::fail ("plugin-policy.json is too large; ignored");
        juce::var parsed;
        if (const auto r = juce::JSON::parse (file.loadFileAsString(), parsed); r.failed() || ! parsed.isObject())
        {
            const auto backup = file.getSiblingFile (file.getFileName() + ".corrupt.bak");
            (void) file.copyFileTo (backup);
            return juce::Result::fail ("plugin-policy.json could not be parsed (backup saved to " + backup.getFileName() + ")");
        }
        *this = fromVar (parsed);
        return juce::Result::ok();
    }

    juce::Result PluginPolicy::save (const juce::File& file) const
    {
        if (! file.getParentDirectory().createDirectory())
            return juce::Result::fail ("could not create " + file.getParentDirectory().getFullPathName());
        juce::TemporaryFile temp (file);
        if (! temp.getFile().replaceWithText (juce::JSON::toString (toVar())) || ! temp.overwriteTargetFileWithTemporary())
            return juce::Result::fail ("could not write " + file.getFullPathName());
        return juce::Result::ok();
    }

    juce::File PluginPolicy::defaultPolicyFile()
    {
#if JUCE_MAC
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Application Support");
#else
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#endif
        return base.getChildFile ("Music Studio").getChildFile ("plugin-policy.json");
    }
}
