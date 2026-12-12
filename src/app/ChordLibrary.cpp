#include "ChordLibrary.h"
#include "ProjectFile.h"

namespace ms::app::chordlib
{
    namespace h = model::harmony;

    namespace
    {
        constexpr int formatVersion = 1;

        juce::var obj() { return juce::var (new juce::DynamicObject()); }
        void set (juce::var& o, const char* key, const juce::var& v) { o.getDynamicObject()->setProperty (key, v); }

        juce::var countsToVar (const h::PairCounts& counts)
        {
            auto o = obj();
            for (const auto& [k, n] : counts)
                o.getDynamicObject()->setProperty (juce::Identifier (juce::String::fromUTF8 (k.c_str())), n);
            return o;
        }

        void addCounts (const juce::var& v, h::PairCounts& into)
        {
            if (auto* o = v.getDynamicObject())
                for (const auto& p : o->getProperties())
                {
                    const auto n = static_cast<int> (p.value);
                    if (n > 0 && n < 1000000)
                        into[p.name.toString().toStdString()] += n;
                }
        }
    }

    std::vector<h::Progression> loadProgressions (const juce::File& file)
    {
        std::vector<h::Progression> out;
        if (! file.existsAsFile())
            return out;
        const auto root = juce::JSON::parse (file.loadFileAsString());
        if (const auto* list = root["progressions"].getArray())
            for (const auto& v : *list)
            {
                if (out.size() >= maxProgressions)
                    break;
                h::Progression p;
                p.name = v["name"].toString().substring (0, 80).toStdString();
                p.feel = v["feel"].toString().substring (0, 200).toStdString();
                p.tags = static_cast<unsigned> (static_cast<int> (v["tags"])) & 31u;
                p.mine = true;
                if (const auto* chords = v["chords"].getArray())
                    for (const auto& c : *chords)
                        if (p.chords.size() < maxChords)
                            p.chords.push_back (chordFromVar (c));
                if (! p.chords.empty())
                    out.push_back (std::move (p));
            }
        return out;
    }

    bool saveProgressions (const juce::File& file, const std::vector<h::Progression>& list)
    {
        auto root = obj();
        set (root, "format", "music-studio-progressions");
        set (root, "version", formatVersion);
        juce::Array<juce::var> items;
        for (const auto& p : list)
        {
            if (static_cast<std::size_t> (items.size()) >= maxProgressions)
                break;
            auto o = obj();
            set (o, "name", juce::String::fromUTF8 (p.name.c_str()));
            if (! p.feel.empty())
                set (o, "feel", juce::String::fromUTF8 (p.feel.c_str()));
            set (o, "tags", static_cast<int> (p.tags));
            juce::Array<juce::var> chords;
            for (const auto& c : p.chords)
            {
                if (static_cast<std::size_t> (chords.size()) >= maxChords)
                    break;
                auto plain = c;
                plain.beat = 0.0;   // timing is not part of a progression
                auto cv = chordToVar (plain);
                if (auto* d = cv.getDynamicObject())
                    d->removeProperty ("beat");
                chords.add (cv);
            }
            set (o, "chords", chords);
            items.add (o);
        }
        set (root, "progressions", items);
        file.getParentDirectory().createDirectory();
        return file.replaceWithText (juce::JSON::toString (root));
    }

    Index buildIndex (const juce::File& folder, const juce::File& cacheFile, const std::function<bool()>& shouldStop)
    {
        Index index;
        if (! folder.isDirectory())
            return index;

        // The cache: path -> (modified, counts).
        struct Entry { juce::int64 modified = 0; juce::var counts; bool hasChords = false; };
        std::map<juce::String, Entry> cache;
        if (cacheFile.existsAsFile())
        {
            const auto root = juce::JSON::parse (cacheFile.loadFileAsString());
            if (static_cast<int> (root["version"]) == formatVersion)
                if (const auto* files = root["files"].getArray())
                    for (const auto& f : *files)
                        cache[f["path"].toString()] = { static_cast<juce::int64> (f["modified"]), f["pairs"], static_cast<bool> (f["chords"]) };
        }

        auto files = folder.findChildFiles (juce::File::findFiles, true, juce::String ("*") + songFileExtension);
        files.sort();
        std::map<juce::String, Entry> fresh;
        for (const auto& file : files)
        {
            if (shouldStop && shouldStop())
                return index;   // stopped: keep the cache as it was
            if (index.scanned >= maxFiles)
                break;
            ++index.scanned;
            const auto path = file.getFullPathName();
            const auto modified = file.getLastModificationTime().toMilliseconds();
            Entry entry;
            if (const auto it = cache.find (path); it != cache.end() && it->second.modified == modified)
                entry = it->second;
            else
            {
                model::Project song;
                entry.modified = modified;
                if (loadProject (file, song).ok())
                {
                    h::PairCounts counts;
                    h::countPairs (song, counts);
                    entry.counts = countsToVar (counts);
                    entry.hasChords = ! song.chords.empty();
                }
                else
                    entry.counts = obj();
            }
            addCounts (entry.counts, index.counts);
            if (entry.hasChords)
                ++index.songs;
            fresh[path] = entry;
        }

        auto root = obj();
        set (root, "version", formatVersion);
        juce::Array<juce::var> list;
        for (const auto& [path, e] : fresh)
        {
            auto o = obj();
            set (o, "path", path);
            set (o, "modified", e.modified);
            set (o, "chords", e.hasChords);
            set (o, "pairs", e.counts.isObject() ? e.counts : obj());
            list.add (o);
        }
        set (root, "files", list);
        cacheFile.getParentDirectory().createDirectory();
        (void) cacheFile.replaceWithText (juce::JSON::toString (root));
        return index;
    }
}
