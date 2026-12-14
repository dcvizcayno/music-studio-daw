#include "BrowserLibrary.h"

#include <algorithm>

namespace ms::app::browser
{
    // =============================================================================================
    // Search

    bool wildcardMatch (const juce::String& pattern, const juce::String& text)
    {
        const auto p = pattern.toLowerCase();
        const auto t = text.toLowerCase();
        const auto* pp = p.toRawUTF8();   // byte-wise is fine: '*' and '?' are ASCII, and a UTF-8
        const auto* tt = t.toRawUTF8();   // character never contains their byte values
        const char* star = nullptr;
        const char* resume = nullptr;
        while (*tt != 0)
        {
            if (*pp == '?')
            {
                // One whole character, not one byte.
                ++pp;
                ++tt;
                while ((static_cast<unsigned char> (*tt) & 0xc0) == 0x80)
                    ++tt;
            }
            else if (*pp == '*')
            {
                star = pp++;
                resume = tt;
            }
            else if (*pp != 0 && *pp == *tt)
            {
                ++pp;
                ++tt;
            }
            else if (star != nullptr)
            {
                pp = star + 1;
                tt = ++resume;
            }
            else
                return false;
        }
        while (*pp == '*')
            ++pp;
        return *pp == 0;
    }

    namespace
    {
        juce::StringArray tokenize (const juce::String& text)
        {
            juce::StringArray tokens;
            juce::String current;
            bool quoted = false, hadQuote = false;
            auto flush = [&]
            {
                if (current.isNotEmpty() || hadQuote)
                    tokens.add (hadQuote ? "\"" + current : current);   // a leading quote marks a literal term
                current.clear();
                hadQuote = false;
            };
            for (auto c : text)
            {
                if (c == '"')
                {
                    if (quoted)
                    {
                        quoted = false;
                        flush();
                    }
                    else
                    {
                        if (current.isNotEmpty())
                            flush();
                        quoted = true;
                        hadQuote = true;
                    }
                }
                else if (! quoted && juce::CharacterFunctions::isWhitespace (c))
                    flush();
                else if (! quoted && (c == '|' || c == '&'))
                {
                    flush();
                    tokens.add (juce::String::charToString (c));
                }
                else
                    current += juce::String::charToString (c);
            }
            flush();
            return tokens;
        }

        juce::StringArray wordsOf (const juce::String& field)
        {
            juce::StringArray words;
            words.addTokens (field, " \t_-", "");
            words.removeEmptyStrings();
            return words;
        }
    }

    Query Query::parse (const juce::String& text)
    {
        Query q;
        std::vector<Term> group;
        bool negateNext = false;
        for (auto token : tokenize (text))
        {
            const bool literal = token.startsWithChar ('"');
            if (literal)
                token = token.substring (1);
            if (! literal)
            {
                if (token == "OR" || token == "|")
                {
                    if (! group.empty())
                        q.groups.push_back (std::move (group));
                    group.clear();
                    negateNext = false;
                    continue;
                }
                if (token == "AND" || token == "&")
                    continue;
                if (token == "NOT" || token == "-" || token == "!")
                {
                    negateNext = ! negateNext;
                    continue;
                }
            }
            Term term;
            term.negate = negateNext;
            negateNext = false;
            if (! literal && (token.startsWithChar ('-') || token.startsWithChar ('!')))
            {
                term.negate = ! term.negate;
                token = token.substring (1);
            }
            if (token.isEmpty())
                continue;
            term.text = token;
            term.wildcard = ! literal && token.containsAnyOf ("*?");
            group.push_back (std::move (term));
        }
        if (! group.empty())
            q.groups.push_back (std::move (group));
        return q;
    }

    bool Query::termMatches (const Term& term, const juce::StringArray& fields)
    {
        for (const auto& field : fields)
        {
            if (! term.wildcard)
            {
                if (field.containsIgnoreCase (term.text))
                    return true;
                continue;
            }
            if (wildcardMatch (term.text, field))
                return true;
            for (const auto& word : wordsOf (field))
                if (wildcardMatch (term.text, word))
                    return true;
        }
        return false;
    }

    bool Query::matches (const juce::StringArray& fields) const
    {
        if (groups.empty())
            return true;
        for (const auto& group : groups)
        {
            const bool all = std::all_of (group.begin(), group.end(), [&] (const Term& t) { return termMatches (t, fields) != t.negate; });
            if (all)
                return true;
        }
        return false;
    }

    // =============================================================================================
    // Starred items and tags

    juce::StringArray parseTags (const juce::String& text)
    {
        juce::StringArray raw, out;
        raw.addTokens (text, ",", "");
        for (auto t : raw)
        {
            t = t.trim();
            if (t.isNotEmpty() && ! out.contains (t, true))
                out.add (t);
        }
        return out;
    }

    void Library::setStarred (const juce::String& key, bool on)
    {
        if (key.isEmpty())
            return;
        const bool changed = on ? starred.insert (key).second : starred.erase (key) > 0;
        dirty = dirty || changed;
    }

    juce::StringArray Library::tags (const juce::String& key) const
    {
        const auto it = tagMap.find (key);
        return it != tagMap.end() ? it->second : juce::StringArray();
    }

    void Library::setTags (const juce::String& key, const juce::StringArray& newTags)
    {
        if (key.isEmpty())
            return;
        auto clean = parseTags (newTags.joinIntoString (","));
        if (clean.isEmpty())
        {
            dirty = tagMap.erase (key) > 0 || dirty;
            return;
        }
        auto& slot = tagMap[key];
        if (slot != clean)
        {
            slot = std::move (clean);
            dirty = true;
        }
    }

    juce::StringArray Library::allTags() const
    {
        juce::StringArray all;
        for (const auto& [key, list] : tagMap)
            for (const auto& t : list)
                if (! all.contains (t, true))
                    all.add (t);
        all.sortNatural();
        return all;
    }

    juce::var Library::toVar() const
    {
        auto* root = new juce::DynamicObject();
        root->setProperty ("version", fileVersion);
        juce::Array<juce::var> stars;
        for (const auto& k : starred)
            stars.add (k);
        root->setProperty ("starred", stars);
        auto* tagObj = new juce::DynamicObject();
        for (const auto& [key, list] : tagMap)
        {
            juce::Array<juce::var> arr;
            for (const auto& t : list)
                arr.add (t);
            tagObj->setProperty (juce::Identifier (key), arr);
        }
        root->setProperty ("tags", juce::var (tagObj));
        return juce::var (root);
    }

    Library Library::fromVar (const juce::var& v)
    {
        Library lib;
        if (const auto* stars = v["starred"].getArray())
            for (const auto& s : *stars)
                if (s.isString() && s.toString().isNotEmpty())
                    lib.starred.insert (s.toString());
        if (const auto* obj = v["tags"].getDynamicObject())
            for (const auto& prop : obj->getProperties())
                if (const auto* arr = prop.value.getArray())
                {
                    juce::StringArray list;
                    for (const auto& t : *arr)
                        if (t.isString())
                            list.add (t.toString());
                    lib.setTags (prop.name.toString(), list);
                }
        lib.dirty = false;
        return lib;
    }

    Library Library::load (const juce::File& file)
    {
        if (! file.existsAsFile())
            return {};
        return fromVar (juce::JSON::parse (file.loadFileAsString()));
    }

    bool Library::save (const juce::File& file)
    {
        if (! file.getParentDirectory().createDirectory().wasOk())
            return false;
        juce::TemporaryFile temp (file);
        if (! temp.getFile().replaceWithText (juce::JSON::toString (toVar())) || ! temp.overwriteTargetFileWithTemporary())
            return false;
        dirty = false;
        return true;
    }

    // =============================================================================================
    // Plugin presets

    juce::File presetsFolder (const juce::File& libraryFolder)
    {
        return libraryFolder.getChildFile ("Presets");
    }

    juce::String safeFileName (const juce::String& name)
    {
        auto s = name.replaceCharacters ("\\/:*?\"<>|", "---------").removeCharacters ("\r\n\t").trim();
        while (s.endsWithChar ('.'))
            s = s.dropLastCharacters (1).trimEnd();
        while (s.startsWithChar ('.'))
            s = s.substring (1).trimStart();
        return s.isEmpty() ? juce::String ("Untitled") : s.substring (0, 120);
    }

    juce::File savePreset (const juce::File& folder, const Preset& meta, const std::vector<std::uint8_t>& state, juce::String& error)
    {
        error.clear();
        if (state.empty())
        {
            error = "The plugin gave no settings to save.";
            return {};
        }
        if (meta.name.trim().isEmpty())
        {
            error = "Give the preset a name.";
            return {};
        }
        const auto dir = folder.getChildFile (safeFileName (meta.pluginName));
        if (const auto r = dir.createDirectory(); r.failed())
        {
            error = "Cannot create " + dir.getFullPathName() + ": " + r.getErrorMessage();
            return {};
        }

        auto* plugin = new juce::DynamicObject();
        plugin->setProperty ("name", meta.pluginName);
        plugin->setProperty ("path", meta.pluginPath);
        plugin->setProperty ("format", meta.pluginFormat);
        plugin->setProperty ("instrument", meta.instrument);
        auto* root = new juce::DynamicObject();
        root->setProperty ("format", Preset::formatName);
        root->setProperty ("version", Preset::fileVersion);
        root->setProperty ("name", meta.name.trim());
        root->setProperty ("plugin", juce::var (plugin));
        root->setProperty ("state", juce::Base64::toBase64 (state.data(), state.size()));

        const auto file = dir.getChildFile (safeFileName (meta.name) + Preset::extension);
        if (! file.replaceWithText (juce::JSON::toString (juce::var (root))))
        {
            error = "Cannot write " + file.getFullPathName();
            return {};
        }
        return file;
    }

    namespace
    {
        /** Reads a preset; with `state` null the settings are checked for presence but not decoded. */
        std::optional<Preset> readPresetFile (const juce::File& file, std::vector<std::uint8_t>* state, juce::String& error)
        {
            error.clear();
            if (state != nullptr)
                state->clear();
            if (! file.existsAsFile())
            {
                error = "Cannot find " + file.getFullPathName();
                return std::nullopt;
            }
            if (file.getSize() > 96ll * 1024 * 1024)   // a 64 MB plugin state in base64, plus room
            {
                error = file.getFileName() + " is too large to be a preset.";
                return std::nullopt;
            }
            const auto v = juce::JSON::parse (file.loadFileAsString());
            if (v["format"].toString() != Preset::formatName)
            {
                error = file.getFileName() + " is not a Music Studio preset.";
                return std::nullopt;
            }
            if (static_cast<int> (v["version"]) > Preset::fileVersion)
            {
                error = file.getFileName() + " was saved by a newer Music Studio.";
                return std::nullopt;
            }
            if (state == nullptr)
            {
                if (v["state"].toString().isEmpty())
                {
                    error = file.getFileName() + " holds no plugin settings.";
                    return std::nullopt;
                }
            }
            else
            {
                juce::MemoryOutputStream decoded;
                if (! juce::Base64::convertFromBase64 (decoded, v["state"].toString()) || decoded.getDataSize() == 0)
                {
                    error = file.getFileName() + " holds no plugin settings.";
                    return std::nullopt;
                }
                const auto* bytes = static_cast<const std::uint8_t*> (decoded.getData());
                state->assign (bytes, bytes + decoded.getDataSize());
            }

            Preset p;
            p.name = v["name"].toString();
            if (p.name.isEmpty())
                p.name = file.getFileNameWithoutExtension();
            const auto plugin = v["plugin"];
            p.pluginName = plugin["name"].toString();
            p.pluginPath = plugin["path"].toString();
            p.pluginFormat = plugin["format"].toString();
            p.instrument = static_cast<bool> (plugin["instrument"]);
            p.file = file;
            return p;
        }
    }

    std::optional<Preset> readPreset (const juce::File& file, std::vector<std::uint8_t>& state, juce::String& error)
    {
        return readPresetFile (file, &state, error);
    }

    std::vector<Preset> findPresets (const juce::File& folder, const juce::String& pluginPath, int maxPresets)
    {
        std::vector<Preset> out;
        if (! folder.isDirectory())
            return out;
        for (const auto& entry : juce::RangedDirectoryIterator (folder, true, juce::String ("*") + Preset::extension))
        {
            juce::String error;
            if (auto p = readPresetFile (entry.getFile(), nullptr, error))
                if (pluginPath.isEmpty() || p->pluginPath == pluginPath)
                    out.push_back (std::move (*p));
            if (static_cast<int> (out.size()) >= maxPresets)
                break;
        }
        std::sort (out.begin(), out.end(), [] (const Preset& a, const Preset& b)
                   {
                       const auto byPlugin = a.pluginName.compareNatural (b.pluginName);
                       return byPlugin != 0 ? byPlugin < 0 : a.name.compareNatural (b.name) < 0;
                   });
        return out;
    }

    // =============================================================================================
    // Sample stepping

    int stepIndex (int current, int direction, int count) noexcept
    {
        if (count <= 0)
            return -1;
        if (current < 0 || current >= count)
            return direction < 0 ? count - 1 : 0;
        return std::clamp (current + (direction < 0 ? -1 : 1), 0, count - 1);
    }
}
