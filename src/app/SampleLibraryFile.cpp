#include "SampleLibraryFile.h"

namespace ms::app::sampleLibrary
{
    namespace samples = model::samples;

    namespace
    {
        juce::String str (const juce::var& v) { return v.isString() ? v.toString() : juce::String(); }
    }

    juce::String wildcard() { return "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"; }

    Library Library::fromJson (const juce::var& v)
    {
        Library lib;
        if (v.getProperty ("format", {}).toString() != "mssamples")
            return lib;
        lib.lastScan = static_cast<juce::int64> (v.getProperty ("scanned", 0));
        if (const auto* list = v.getProperty ("files", {}).getArray())
            for (const auto& item : *list)
            {
                samples::Entry e;
                e.path = str (item.getProperty ("path", {})).toStdString();
                if (e.path.empty())
                    continue;
                e.size = static_cast<juce::int64> (item.getProperty ("size", 0));
                e.modified = static_cast<juce::int64> (item.getProperty ("modified", 0));
                e.category = samples::categoryFromString (str (item.getProperty ("category", {})).toStdString())
                                 .value_or (samples::Category::other);
                e.source = samples::sourceFromString (str (item.getProperty ("source", {})).toStdString());
                if (const auto* styles = item.getProperty ("styles", {}).getArray())
                    for (const auto& s : *styles)
                        if (s.isString())
                            e.styles.push_back (s.toString().toStdString());
                e.rootKey = juce::jlimit (-1, 127, static_cast<int> (item.getProperty ("root", -1)));
                e.lengthSec = static_cast<double> (item.getProperty ("length", 0.0));
                e.analysed = static_cast<bool> (item.getProperty ("analysed", false));
                if (const auto featVar = item.getProperty ("features", {}); featVar.isObject())
                {
                    samples::Features f;
                    f.lengthSec = static_cast<double> (featVar.getProperty ("len", e.lengthSec));
                    f.attackSec = static_cast<double> (featVar.getProperty ("att", 0.0));
                    f.decaySec = static_cast<double> (featVar.getProperty ("dec", 0.0));
                    f.lowRatio = static_cast<double> (featVar.getProperty ("low", 0.0));
                    f.lowMidRatio = static_cast<double> (featVar.getProperty ("lmid", 0.0));
                    f.midRatio = static_cast<double> (featVar.getProperty ("mid", 0.0));
                    f.highMidRatio = static_cast<double> (featVar.getProperty ("hmid", 0.0));
                    f.highRatio = static_cast<double> (featVar.getProperty ("high", 0.0));
                    f.clickRatio = static_cast<double> (featVar.getProperty ("click", 0.0));
                    f.brightHz = static_cast<double> (featVar.getProperty ("bright", 0.0));
                    f.pitchHz = static_cast<double> (featVar.getProperty ("pitch", 0.0));
                    f.crestDb = static_cast<double> (featVar.getProperty ("crest", 0.0));
                    f.earlyBursts = static_cast<int> (featVar.getProperty ("bursts", 0));
                    f.onsets = static_cast<int> (featVar.getProperty ("onsets", 0));
                    if (f.lengthSec > 0.0)
                        e.features = f;
                }
                lib.byPath[e.path] = std::move (e);
            }
        return lib;
    }

    juce::var Library::toJson() const
    {
        juce::Array<juce::var> files;
        for (const auto& [path, e] : byPath)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("path", juce::String::fromUTF8 (e.path.c_str()));
            o->setProperty ("size", static_cast<juce::int64> (e.size));
            o->setProperty ("modified", static_cast<juce::int64> (e.modified));
            o->setProperty ("category", samples::toString (e.category));
            o->setProperty ("source", samples::toString (e.source));
            if (! e.styles.empty())
            {
                juce::Array<juce::var> styles;
                for (const auto& s : e.styles)
                    styles.add (juce::String (s));
                o->setProperty ("styles", styles);
            }
            if (e.rootKey >= 0)
                o->setProperty ("root", e.rootKey);
            o->setProperty ("length", e.lengthSec);
            o->setProperty ("analysed", e.analysed);
            if (e.features.has_value())
            {
                const auto& f = *e.features;
                auto* fo = new juce::DynamicObject();
                fo->setProperty ("len", f.lengthSec);
                fo->setProperty ("att", f.attackSec);
                fo->setProperty ("dec", f.decaySec);
                fo->setProperty ("low", f.lowRatio);
                fo->setProperty ("lmid", f.lowMidRatio);
                fo->setProperty ("mid", f.midRatio);
                fo->setProperty ("hmid", f.highMidRatio);
                fo->setProperty ("high", f.highRatio);
                fo->setProperty ("click", f.clickRatio);
                fo->setProperty ("bright", f.brightHz);
                fo->setProperty ("pitch", f.pitchHz);
                fo->setProperty ("crest", f.crestDb);
                fo->setProperty ("bursts", f.earlyBursts);
                fo->setProperty ("onsets", f.onsets);
                o->setProperty ("features", juce::var (fo));
            }
            files.add (juce::var (o));
        }
        auto* root = new juce::DynamicObject();
        root->setProperty ("format", "mssamples");
        root->setProperty ("version", 2);
        root->setProperty ("scanned", lastScan);
        root->setProperty ("files", files);
        return juce::var (root);
    }

    Library Library::load (const juce::File& file)
    {
        if (! file.existsAsFile())
            return {};
        return fromJson (juce::JSON::parse (file));
    }

    bool Library::save (const juce::File& file) const
    {
        (void) file.getParentDirectory().createDirectory();
        return file.replaceWithText (juce::JSON::toString (toJson(), true));
    }

    const samples::Entry* Library::find (const juce::String& path) const
    {
        const auto it = byPath.find (path.toStdString());
        return it != byPath.end() ? &it->second : nullptr;
    }

    void Library::put (samples::Entry e)
    {
        auto key = e.path;
        byPath[key] = std::move (e);
    }

    bool Library::correct (const juce::String& path, samples::Category c)
    {
        const auto it = byPath.find (path.toStdString());
        if (it == byPath.end())
            return false;
        samples::correct (it->second, c);
        return true;
    }

    int Library::count (samples::Category c) const
    {
        int n = 0;
        for (const auto& [path, e] : byPath)
            n += e.category == c ? 1 : 0;
        return n;
    }

    juce::String sampleForVoice (const Library& lib, model::grooves::Voice voice,
                                 const std::function<bool (const juce::String&)>& isStarred)
    {
        using V = model::grooves::Voice;
        using C = samples::Category;
        auto hasStyle = [] (const samples::Entry& e, const char* style)
        {
            return std::find (e.styles.begin(), e.styles.end(), style) != e.styles.end();
        };
        auto nameHas = [] (const samples::Entry& e, std::initializer_list<const char*> any)
        {
            const auto w = samples::words (juce::File (juce::String::fromUTF8 (e.path.c_str())).getFileNameWithoutExtension().toStdString());
            for (const auto* a : any)
                if (std::find (w.begin(), w.end(), a) != w.end())
                    return true;
            return false;
        };

        std::function<bool (const samples::Entry&)> wanted;
        switch (voice)
        {
            case V::kick:       wanted = [] (const samples::Entry& e) { return e.category == C::kick; }; break;
            case V::snare:      wanted = [&] (const samples::Entry& e) { return e.category == C::snare && ! hasStyle (e, "rim"); }; break;
            case V::crossStick: wanted = [&] (const samples::Entry& e) { return e.category == C::snare && hasStyle (e, "rim"); }; break;
            case V::clap:       wanted = [] (const samples::Entry& e) { return e.category == C::clap; }; break;
            case V::closedHat:  wanted = [] (const samples::Entry& e) { return e.category == C::closedHat; }; break;
            case V::openHat:    wanted = [] (const samples::Entry& e) { return e.category == C::openHat; }; break;
            case V::ride:       wanted = [] (const samples::Entry& e) { return e.category == C::ride; }; break;
            case V::crash:      wanted = [] (const samples::Entry& e) { return e.category == C::cymbal; }; break;
            case V::cowbell:    wanted = [] (const samples::Entry& e) { return e.category == C::cowbell; }; break;
            case V::clave:      wanted = [&] (const samples::Entry& e) { return e.category == C::percussion && nameHas (e, { "clave", "claves" }); }; break;
            case V::shaker:     wanted = [&] (const samples::Entry& e) { return e.category == C::percussion && nameHas (e, { "shaker", "shakers", "maraca", "maracas" }); }; break;
            case V::conga:      wanted = [&] (const samples::Entry& e) { return e.category == C::percussion && nameHas (e, { "conga", "congas" }); }; break;
            case V::highTom:
            case V::lowTom:
            {
                // Toms by pitch: the highest root key for the high tom, the lowest for the low one.
                const samples::Entry* best = nullptr;
                for (const auto& [path, e] : lib.entries())
                    if (e.category == C::tom && juce::File (juce::String::fromUTF8 (path.c_str())).existsAsFile())
                        if (best == nullptr || (voice == V::highTom ? e.rootKey > best->rootKey : e.rootKey < best->rootKey))
                            best = &e;
                return best != nullptr ? juce::String::fromUTF8 (best->path.c_str()) : juce::String();
            }
            case V::pedalHat:
                return {};   // a pedal hat is rarely its own sample: the built-in one is used
        }

        juce::String first;
        for (const auto& [path, e] : lib.entries())   // sorted by path
        {
            if (! wanted (e))
                continue;
            const auto p = juce::String::fromUTF8 (path.c_str());
            if (! juce::File (p).existsAsFile())
                continue;
            if (isStarred && isStarred (p))
                return p;
            if (first.isEmpty())
                first = p;
        }
        return first;
    }

    std::optional<samples::Features> analyseFile (juce::AudioFormatManager& formats, const juce::File& file, double maxSeconds)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            return std::nullopt;
        const auto wanted = std::min<juce::int64> (reader->lengthInSamples, static_cast<juce::int64> (maxSeconds * reader->sampleRate));
        const auto n = static_cast<int> (wanted);
        juce::AudioBuffer<float> buffer (static_cast<int> (std::min (reader->numChannels, 2u)), n);
        if (! reader->read (&buffer, 0, n, 0, true, buffer.getNumChannels() > 1))
            return std::nullopt;
        std::vector<float> mono (static_cast<size_t> (n));
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            const auto* src = buffer.getReadPointer (ch);
            for (int i = 0; i < n; ++i)
                mono[static_cast<size_t> (i)] += src[i] / static_cast<float> (buffer.getNumChannels());
        }
        return samples::analyse (mono.data(), n, reader->sampleRate,
                                 static_cast<double> (reader->lengthInSamples) / reader->sampleRate);
    }

    samples::Entry refresh (juce::AudioFormatManager& formats, const juce::File& file, const samples::Entry* previous)
    {
        const auto size = file.getSize();
        const auto modified = file.getLastModificationTime().toMilliseconds();
        if (previous != nullptr && previous->size == size && previous->modified == modified
            && (! previous->analysed || previous->features.has_value()))
            return *previous;

        samples::Entry e;
        e.path = file.getFullPathName().toStdString();
        e.size = size;
        e.modified = modified;
        if (previous != nullptr && previous->source == samples::Source::user)
        {
            e.category = previous->category;   // the user's word stands when the file changes
            e.source = samples::Source::user;
        }
        const auto features = analyseFile (formats, file);
        e.analysed = features.has_value();
        samples::classify (e, features.value_or (samples::Features {}));
        return e;
    }

    Library merge (const Library& previous, const std::vector<samples::Entry>& found, const juce::Array<juce::File>& roots)
    {
        Library out;
        for (const auto& e : found)
            out.put (e);
        for (const auto& [path, e] : previous.entries())
        {
            if (out.find (juce::String::fromUTF8 (path.c_str())) != nullptr)
                continue;
            const juce::File file (juce::String::fromUTF8 (path.c_str()));
            bool rootThere = false, underARoot = false;
            for (const auto& r : roots)
                if (file.isAChildOf (r))
                {
                    underARoot = true;
                    rootThere = rootThere || r.isDirectory();
                }
            // Gone from a folder that is there: drop it. Folder missing (unplugged drive): keep it.
            if (underARoot && ! rootThere)
                out.put (e);
        }
        out.setScannedAt (juce::Time::currentTimeMillis());
        return out;
    }

    Scanner::Scanner (juce::Array<juce::File> r, Library prev, int max)
        : juce::Thread ("Sample library scan"), roots (std::move (r)), previous (std::move (prev)), maxFiles (max)
    {
    }

    Scanner::~Scanner()
    {
        stopThread (4000);
    }

    juce::String Scanner::status() const
    {
        const int t = total.load();
        if (t == 0)
            return "Looking for samples...";
        return "Sorting samples: " + juce::String (progress.load()) + " of " + juce::String (t);
    }

    Library Scanner::take()
    {
        const std::lock_guard<std::mutex> g (lock);
        return std::move (result);
    }

    void Scanner::run()
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        std::vector<juce::File> files;
        for (const auto& root : roots)
        {
            if (! root.isDirectory())
                continue;
            for (const auto& entry : juce::RangedDirectoryIterator (root, true, wildcard()))
            {
                if (threadShouldExit() || static_cast<int> (files.size()) >= maxFiles)
                    break;
                if (std::find (files.begin(), files.end(), entry.getFile()) == files.end())
                    files.push_back (entry.getFile());
            }
        }
        total = static_cast<int> (files.size());

        std::vector<samples::Entry> found;
        found.reserve (files.size());
        for (const auto& f : files)
        {
            if (threadShouldExit())
                break;
            found.push_back (refresh (formats, f, previous.find (f.getFullPathName())));
            ++progress;
        }

        // A cancelled scan keeps everything it did not reach.
        auto merged = threadShouldExit() ? previous : merge (previous, found, roots);
        if (threadShouldExit())
            for (const auto& e : found)
                merged.put (e);
        {
            const std::lock_guard<std::mutex> g (lock);
            result = std::move (merged);
        }
        done = true;
    }

    SimilarityJob::SimilarityJob (juce::File t, juce::Array<juce::File> r, Library prev, int maxF, int maxR)
        : juce::Thread ("Sample similarity search"),
          target (std::move (t)),
          roots (std::move (r)),
          previous (std::move (prev)),
          maxFiles (maxF),
          maxResults (maxR)
    {
    }

    SimilarityJob::~SimilarityJob()
    {
        stopThread (4000);
    }

    juce::String SimilarityJob::status() const
    {
        const int t = total.load();
        if (t == 0)
            return "Analysing target sound...";
        return "Analysing similar sounds: " + juce::String (progress.load()) + " of " + juce::String (t);
    }

    SimilarityResult SimilarityJob::take()
    {
        const std::lock_guard<std::mutex> g (lock);
        return std::move (result);
    }

    void SimilarityJob::run()
    {
        SimilarityResult out;
        out.targetFile = target;

        if (cancelledNow())
        {
            out.cancelled = true;
            out.updatedLibrary = previous;
            const std::lock_guard<std::mutex> g (lock);
            result = std::move (out);
            done = true;
            return;
        }

        if (! target.existsAsFile())
        {
            out.updatedLibrary = previous;
            out.error = "Source file is missing: " + target.getFileName();
            const std::lock_guard<std::mutex> g (lock);
            result = std::move (out);
            done = true;
            return;
        }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        const auto targetEntry = refresh (formats, target, previous.find (target.getFullPathName()));
        if (! targetEntry.analysed || ! targetEntry.features.has_value())
        {
            out.updatedLibrary = previous;
            out.error = "Could not analyse " + target.getFileName() + " (silent or unsupported audio).";
            const std::lock_guard<std::mutex> g (lock);
            result = std::move (out);
            done = true;
            return;
        }
        out.targetFeatures = targetEntry.features;

        std::vector<juce::File> files;
        for (const auto& root : roots)
        {
            if (cancelledNow())
                break;
            if (! root.isDirectory())
                continue;
            for (const auto& entry : juce::RangedDirectoryIterator (root, true, wildcard()))
            {
                if (cancelledNow() || static_cast<int> (files.size()) >= maxFiles)
                    break;
                if (std::find (files.begin(), files.end(), entry.getFile()) == files.end())
                    files.push_back (entry.getFile());
            }
        }
        total = static_cast<int> (files.size());

        std::vector<samples::Entry> found;
        found.reserve (files.size());
        for (const auto& f : files)
        {
            if (cancelledNow())
                break;
            if (! f.existsAsFile())
            {
                ++progress;
                continue;
            }
            found.push_back (refresh (formats, f, previous.find (f.getFullPathName())));
            ++progress;
        }

        if (cancelledNow())
        {
            out.cancelled = true;
            auto partial = previous;
            for (const auto& e : found)
                partial.put (e);
            out.updatedLibrary = std::move (partial);
            const std::lock_guard<std::mutex> g (lock);
            result = std::move (out);
            done = true;
            return;
        }

        auto merged = merge (previous, found, roots);

        // Rank only files that currently exist on disk and are not the target file itself.
        std::vector<samples::Entry> candidates;
        candidates.reserve (merged.entries().size());
        for (const auto& [path, e] : merged.entries())
        {
            const juce::File f (juce::String::fromUTF8 (path.c_str()));
            if (f == target || ! f.existsAsFile())
                continue;
            candidates.push_back (e);
        }

        samples::SimilarOptions opts;
        opts.maxResults = maxResults;
        out.matches = samples::findSimilar (*out.targetFeatures, candidates, target.getFullPathName().toStdString(), opts);
        out.updatedLibrary = std::move (merged);

        {
            const std::lock_guard<std::mutex> g (lock);
            result = std::move (out);
        }
        done = true;
    }
}
