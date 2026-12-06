#include "ProjectFile.h"

namespace ms::app
{
    namespace
    {
        using juce::var;

        var obj() { return var (new juce::DynamicObject()); }
        void set (var& o, const char* key, const var& v) { o.getDynamicObject()->setProperty (key, v); }
        juce::String idText (model::Id id) { return juce::String (static_cast<juce::int64> (id)); }
        model::Id idFrom (const var& v) { return static_cast<model::Id> (v.toString().getLargeIntValue()); }
        juce::String colourText (std::uint32_t c) { return juce::String::toHexString (static_cast<int> (c)).paddedLeft ('0', 8); }
        std::uint32_t colourFrom (const var& v, std::uint32_t fallback)
        {
            const auto s = v.toString();
            return s.isEmpty() ? fallback : static_cast<std::uint32_t> (s.getHexValue64());
        }
        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
        std::string str (const var& v) { return v.toString().toStdString(); }

        double num (const var& v, double fallback) { return v.isVoid() ? fallback : static_cast<double> (v); }
        bool flag (const var& v, bool fallback) { return v.isVoid() ? fallback : static_cast<bool> (v); }
    }

    juce::String projectToJson (const model::Project& p)
    {
        auto root = obj();
        set (root, "format", "music-studio-song");
        set (root, "version", songFormatVersion);
        set (root, "nextId", idText (p.peekNextId()));
        set (root, "bpm", p.bpm);
        set (root, "timeSignature", juce::String (p.timeSigNumerator) + "/" + juce::String (p.timeSigDenominator));
        set (root, "loopEnabled", p.loopEnabled);
        set (root, "loopStart", p.loopStartBeat);
        set (root, "loopEnd", p.loopEndBeat);

        juce::Array<var> instruments;
        for (const auto& i : p.instruments)
        {
            auto o = obj();
            set (o, "id", idText (i.id));
            set (o, "name", utf8 (i.name));
            set (o, "kind", model::toString (i.kind));
            set (o, "plugin", utf8 (i.pluginPath));
            set (o, "preset", utf8 (i.preset));
            set (o, "colour", colourText (i.colour));
            set (o, "volume", i.volume);
            set (o, "pan", i.pan);
            set (o, "muted", i.muted);
            set (o, "mixerChannel", i.mixerChannel);
            instruments.add (o);
        }
        set (root, "instruments", instruments);

        juce::Array<var> patterns;
        for (const auto& pat : p.patterns)
        {
            auto o = obj();
            set (o, "id", idText (pat.id));
            set (o, "name", utf8 (pat.name));
            set (o, "colour", colourText (pat.colour));
            set (o, "lengthSteps", pat.lengthSteps);

            auto steps = obj();
            for (const auto& [inst, lane] : pat.steps)
            {
                juce::Array<var> values;
                for (auto v : lane)
                    values.add (static_cast<int> (v));
                set (steps, idText (inst).toRawUTF8(), values);
            }
            set (o, "steps", steps);

            auto notes = obj();
            for (const auto& [inst, list] : pat.notes)
            {
                juce::Array<var> values;
                for (const auto& n : list)
                {
                    auto nv = obj();
                    set (nv, "start", n.startBeat);
                    set (nv, "length", n.lengthBeats);
                    set (nv, "key", n.key);
                    set (nv, "velocity", n.velocity);
                    values.add (nv);
                }
                set (notes, idText (inst).toRawUTF8(), values);
            }
            set (o, "notes", notes);
            patterns.add (o);
        }
        set (root, "patterns", patterns);

        juce::Array<var> tracks;
        for (const auto& t : p.tracks)
        {
            auto o = obj();
            set (o, "id", idText (t.id));
            set (o, "name", utf8 (t.name));
            set (o, "colour", colourText (t.colour));
            set (o, "muted", t.muted);
            set (o, "armed", t.armed);
            set (o, "mixerChannel", t.mixerChannel);

            juce::Array<var> clips;
            for (const auto& c : t.clips)
            {
                auto cv = obj();
                set (cv, "kind", c.kind == model::ClipKind::audio ? "audio" : "pattern");
                set (cv, "start", c.startBeat);
                set (cv, "length", c.lengthBeats);
                if (c.kind == model::ClipKind::audio)
                {
                    set (cv, "file", utf8 (c.audioFile));
                    set (cv, "offsetSeconds", c.audioOffsetSeconds);
                    set (cv, "gain", c.gain);
                }
                else
                {
                    set (cv, "pattern", idText (c.patternId));
                }
                clips.add (cv);
            }
            set (o, "clips", clips);
            tracks.add (o);
        }
        set (root, "tracks", tracks);

        juce::Array<var> mixer;
        for (const auto& m : p.mixer)
        {
            auto o = obj();
            set (o, "name", utf8 (m.name));
            set (o, "volume", m.volume);
            set (o, "pan", m.pan);
            set (o, "muted", m.muted);
            set (o, "solo", m.solo);
            juce::Array<var> inserts;
            for (const auto& path : m.inserts)
                inserts.add (utf8 (path));
            set (o, "inserts", inserts);
            mixer.add (o);
        }
        set (root, "mixer", mixer);

        return juce::JSON::toString (root, false, 6);
    }

    core::Result projectFromJson (const juce::String& json, model::Project& out)
    {
        var root;
        if (const auto parsed = juce::JSON::parse (json, root); parsed.failed())
            return core::Result::failure ("This file is not valid JSON: " + parsed.getErrorMessage().toStdString());

        if (root["format"].toString() != "music-studio-song")
            return core::Result::failure ("This is not a Music Studio song file.");

        const int version = root["version"];
        if (version > songFormatVersion)
            return core::Result::failure ("This song was saved by a newer version of Music Studio.");

        model::Project p;
        p.mixer.clear();
        p.bpm = juce::jlimit (20.0, 999.0, num (root["bpm"], 120.0));
        const auto sig = root["timeSignature"].toString();
        if (sig.contains ("/"))
        {
            p.timeSigNumerator = juce::jlimit (1, 32, sig.upToFirstOccurrenceOf ("/", false, false).getIntValue());
            p.timeSigDenominator = juce::jlimit (1, 32, sig.fromFirstOccurrenceOf ("/", false, false).getIntValue());
        }
        p.loopEnabled = flag (root["loopEnabled"], true);
        p.loopStartBeat = num (root["loopStart"], 0.0);
        p.loopEndBeat = num (root["loopEnd"], 16.0);

        model::Id maxId = 0;
        auto track = [&maxId] (model::Id id) { maxId = std::max (maxId, id); return id; };

        if (const auto* arr = root["instruments"].getArray())
            for (const auto& v : *arr)
            {
                model::Instrument i;
                i.id = track (idFrom (v["id"]));
                i.name = str (v["name"]);
                i.kind = model::instrumentKindFromString (str (v["kind"])).value_or (model::InstrumentKind::synth);
                i.pluginPath = str (v["plugin"]);
                i.preset = v["preset"].isVoid() ? "keys" : str (v["preset"]);
                i.colour = colourFrom (v["colour"], i.colour);
                i.volume = static_cast<float> (num (v["volume"], 0.8));
                i.pan = static_cast<float> (num (v["pan"], 0.0));
                i.muted = flag (v["muted"], false);
                i.mixerChannel = static_cast<int> (num (v["mixerChannel"], 0));
                p.instruments.push_back (i);
            }

        if (const auto* arr = root["patterns"].getArray())
            for (const auto& v : *arr)
            {
                model::Pattern pat;
                pat.id = track (idFrom (v["id"]));
                pat.name = str (v["name"]);
                pat.colour = colourFrom (v["colour"], pat.colour);
                pat.lengthSteps = juce::jlimit (1, 256, static_cast<int> (num (v["lengthSteps"], 16)));

                if (auto* steps = v["steps"].getDynamicObject())
                    for (const auto& prop : steps->getProperties())
                    {
                        auto& lane = pat.steps[static_cast<model::Id> (prop.name.toString().getLargeIntValue())];
                        if (const auto* values = prop.value.getArray())
                            for (const auto& s : *values)
                                lane.push_back (static_cast<std::uint8_t> (juce::jlimit (0, 127, static_cast<int> (s))));
                    }

                if (auto* notes = v["notes"].getDynamicObject())
                    for (const auto& prop : notes->getProperties())
                    {
                        auto& list = pat.notes[static_cast<model::Id> (prop.name.toString().getLargeIntValue())];
                        if (const auto* values = prop.value.getArray())
                            for (const auto& nv : *values)
                            {
                                model::Note n;
                                n.startBeat = num (nv["start"], 0.0);
                                n.lengthBeats = num (nv["length"], 0.25);
                                n.key = juce::jlimit (0, 127, static_cast<int> (num (nv["key"], 60)));
                                n.velocity = static_cast<float> (juce::jlimit (0.0, 1.0, num (nv["velocity"], 0.8)));
                                list.push_back (n);
                            }
                    }
                p.patterns.push_back (std::move (pat));
            }

        if (const auto* arr = root["tracks"].getArray())
            for (const auto& v : *arr)
            {
                model::Track t;
                t.id = track (idFrom (v["id"]));
                t.name = str (v["name"]);
                t.colour = colourFrom (v["colour"], t.colour);
                t.muted = flag (v["muted"], false);
                t.armed = flag (v["armed"], false);
                t.mixerChannel = static_cast<int> (num (v["mixerChannel"], 0));
                if (const auto* clips = v["clips"].getArray())
                    for (const auto& cv : *clips)
                    {
                        model::Clip c;
                        c.kind = cv["kind"].toString() == "audio" ? model::ClipKind::audio : model::ClipKind::pattern;
                        c.startBeat = std::max (0.0, num (cv["start"], 0.0));
                        c.lengthBeats = std::max (0.0625, num (cv["length"], 4.0));
                        c.audioFile = str (cv["file"]);
                        c.audioOffsetSeconds = num (cv["offsetSeconds"], 0.0);
                        c.gain = static_cast<float> (num (cv["gain"], 1.0));
                        c.patternId = idFrom (cv["pattern"]);
                        t.clips.push_back (c);
                    }
                p.tracks.push_back (std::move (t));
            }

        if (const auto* arr = root["mixer"].getArray())
            for (const auto& v : *arr)
            {
                model::MixerChannel m;
                m.name = str (v["name"]);
                m.volume = static_cast<float> (num (v["volume"], 0.8));
                m.pan = static_cast<float> (num (v["pan"], 0.0));
                m.muted = flag (v["muted"], false);
                m.solo = flag (v["solo"], false);
                if (const auto* inserts = v["inserts"].getArray())
                    for (const auto& path : *inserts)
                        m.inserts.push_back (str (path));
                p.mixer.push_back (m);
            }

        if (p.mixer.empty())
            p.mixer.push_back ({ "Master", 1.0f, 0.0f, false, false, {} });
        if (p.mixer.size() > static_cast<size_t> (model::Project::maxMixerChannels))
            p.mixer.resize (static_cast<size_t> (model::Project::maxMixerChannels));

        // Clip ids are not stored; give every clip and note a fresh id.
        p.setNextId (std::max (maxId + 1, idFrom (root["nextId"])));
        for (auto& t : p.tracks)
            for (auto& c : t.clips)
                c.id = p.newId();
        for (auto& pat : p.patterns)
            for (auto& [inst, list] : pat.notes)
                for (auto& n : list)
                    n.id = p.newId();

        out = std::move (p);
        return core::Result::success();
    }

    core::Result saveProject (const model::Project& p, const juce::File& file)
    {
        // Write to a temporary file first so a crash never leaves a half-written song.
        juce::TemporaryFile temp (file);
        if (! temp.getFile().replaceWithText (projectToJson (p), false, false, "\n"))
            return core::Result::failure ("Could not write " + file.getFullPathName().toStdString());
        if (! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Could not replace " + file.getFullPathName().toStdString());
        return core::Result::success();
    }

    core::Result loadProject (const juce::File& file, model::Project& out)
    {
        if (! file.existsAsFile())
            return core::Result::failure ("File not found: " + file.getFullPathName().toStdString());
        return projectFromJson (file.loadFileAsString(), out);
    }
}
