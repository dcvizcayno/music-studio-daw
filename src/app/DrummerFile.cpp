#include "DrummerFile.h"

#include <algorithm>

namespace ms::app::drummerFile
{
    namespace drums = model::drummer;

    namespace
    {
        constexpr int kitVersion = 1;
        constexpr juce::int64 largestKitFile = 4 * 1024 * 1024;

        juce::var obj() { return juce::var (new juce::DynamicObject()); }
        void set (juce::var& o, const char* key, const juce::var& v) { o.getDynamicObject()->setProperty (key, v); }
        juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
        std::string str (const juce::var& v) { return v.isVoid() ? std::string() : v.toString().toStdString(); }

        double num (const juce::var& v, double fallback)
        {
            return v.isInt() || v.isInt64() || v.isDouble() ? static_cast<double> (v) : fallback;
        }
        void read (const juce::var& o, const char* key, float& to) { to = static_cast<float> (num (o[key], to)); }
        void read (const juce::var& o, const char* key, int& to) { to = static_cast<int> (juce::jlimit (-1.0e6, 1.0e6, num (o[key], to))); }
        void read (const juce::var& o, const char* key, bool& to) { if (o[key].isBool()) to = static_cast<bool> (o[key]); }

        /** Writes a number or switch only when it differs from what an empty kit has. */
        template <typename T>
        void put (juce::var& o, const char* key, T value, T standard)
        {
            if (value != standard)
            {
                if constexpr (std::is_same_v<T, float>)
                    set (o, key, static_cast<double> (value));
                else
                    set (o, key, value);
            }
        }

        /** A full path of any system: a kit made on a Mac keeps its outside samples' paths on Windows. */
        bool isFullPath (const juce::String& path)
        {
            return juce::File::isAbsolutePath (path) || path.startsWithChar ('/') || path.startsWith ("\\\\") || path.substring (1, 2) == ":";
        }

        const char* playId (drums::LayerPlay p) noexcept
        {
            switch (p)
            {
                case drums::LayerPlay::cycle:       return "cycle";
                case drums::LayerPlay::random:      return "random";
                case drums::LayerPlay::randomFresh: return "randomFresh";
                case drums::LayerPlay::together:    break;
            }
            return "together";
        }

        juce::var envelopeVar (const drums::Envelope& e)
        {
            const drums::Envelope d;
            auto o = obj();
            put (o, "on", e.on, d.on);
            put (o, "attack", e.attack, d.attack);
            put (o, "decay", e.decay, d.decay);
            put (o, "sustain", e.sustain, d.sustain);
            put (o, "release", e.release, d.release);
            put (o, "attackBend", e.attackBend, d.attackBend);
            put (o, "decayBend", e.decayBend, d.decayBend);
            put (o, "releaseBend", e.releaseBend, d.releaseBend);
            put (o, "amount", e.amount, d.amount);
            return o;
        }

        drums::Envelope envelopeFrom (const juce::var& o)
        {
            drums::Envelope e;
            read (o, "on", e.on);
            read (o, "attack", e.attack);
            read (o, "decay", e.decay);
            read (o, "sustain", e.sustain);
            read (o, "release", e.release);
            read (o, "attackBend", e.attackBend);
            read (o, "decayBend", e.decayBend);
            read (o, "releaseBend", e.releaseBend);
            read (o, "amount", e.amount);
            return e;
        }
    }

    juce::var toVar (const drums::Kit& kit)
    {
        const drums::Pad d;
        const drums::Envelope plain;
        const drums::Layer dl;
        auto root = obj();
        set (root, "version", kitVersion);
        set (root, "preset", utf8 (kit.preset));
        set (root, "name", utf8 (kit.name));
        juce::Array<juce::var> pads;
        for (const auto& p : kit.pads)
        {
            auto o = obj();
            set (o, "name", utf8 (p.name));
            set (o, "part", utf8 (p.part));
            set (o, "colour", p.colour);
            set (o, "note", p.note);
            put (o, "volume", p.volume, d.volume);
            put (o, "pan", p.pan, d.pan);
            put (o, "pitch", p.pitch, d.pitch);
            put (o, "muted", p.muted, d.muted);
            put (o, "solo", p.solo, d.solo);
            put (o, "scaleVolume", p.scaleVolume, d.scaleVolume);
            put (o, "cut", p.cut, d.cut);
            put (o, "cutBy", p.cutBy, d.cutBy);
            put (o, "output", p.output, d.output);
            put (o, "lockLayers", p.lockLayers, d.lockLayers);
            if (p.layerPlay != d.layerPlay)
                set (o, "layerPlay", playId (p.layerPlay));
            if (! (p.volumeEnv == plain))
                set (o, "volumeEnvelope", envelopeVar (p.volumeEnv));
            if (! (p.panEnv == plain))
                set (o, "panEnvelope", envelopeVar (p.panEnv));
            juce::Array<juce::var> layers;
            for (const auto& l : p.layers)
            {
                auto lo = obj();
                if (! l.file.empty())
                    set (lo, "file", utf8 (l.file));
                if (! l.sound.empty())
                    set (lo, "sound", utf8 (l.sound));
                put (lo, "volume", l.volume, dl.volume);
                put (lo, "pan", l.pan, dl.pan);
                put (lo, "tune", l.tune, dl.tune);
                put (lo, "reverse", l.reverse, dl.reverse);
                set (lo, "low", l.lowVelocity);
                set (lo, "high", l.highVelocity);
                layers.add (lo);
            }
            set (o, "layers", layers);
            pads.add (o);
        }
        set (root, "pads", pads);
        return root;
    }

    drums::Kit fromVar (const juce::var& root)
    {
        drums::Kit kit;
        kit.preset = str (root["preset"]);
        kit.name = str (root["name"]);
        if (const auto* pads = root["pads"].getArray())
            for (const auto& o : *pads)
            {
                if (static_cast<int> (kit.pads.size()) >= drums::padCount)
                    break;
                drums::Pad p;
                p.name = str (o["name"]);
                p.part = str (o["part"]);
                read (o, "colour", p.colour);
                read (o, "note", p.note);
                read (o, "volume", p.volume);
                read (o, "pan", p.pan);
                read (o, "pitch", p.pitch);
                read (o, "muted", p.muted);
                read (o, "solo", p.solo);
                read (o, "scaleVolume", p.scaleVolume);
                read (o, "cut", p.cut);
                read (o, "cutBy", p.cutBy);
                read (o, "output", p.output);
                read (o, "lockLayers", p.lockLayers);
                const auto play = str (o["layerPlay"]);
                for (const auto mode : { drums::LayerPlay::cycle, drums::LayerPlay::random, drums::LayerPlay::randomFresh })
                    if (play == playId (mode))
                        p.layerPlay = mode;
                p.volumeEnv = envelopeFrom (o["volumeEnvelope"]);
                p.panEnv = envelopeFrom (o["panEnvelope"]);
                if (const auto* layers = o["layers"].getArray())
                    for (const auto& lo : *layers)
                    {
                        if (static_cast<int> (p.layers.size()) >= drums::maxLayers)
                            break;
                        drums::Layer l;
                        l.file = str (lo["file"]);
                        l.sound = str (lo["sound"]);
                        if (l.empty())
                            continue;
                        read (lo, "volume", l.volume);
                        read (lo, "pan", l.pan);
                        read (lo, "tune", l.tune);
                        read (lo, "reverse", l.reverse);
                        read (lo, "low", l.lowVelocity);
                        read (lo, "high", l.highVelocity);
                        p.layers.push_back (std::move (l));
                    }
                kit.pads.push_back (std::move (p));
            }
        drums::sanitise (kit);
        return kit;
    }

    core::Result save (const drums::Kit& kit, const juce::File& file)
    {
        auto portable = kit;
        portable.preset.clear();   // a kit of the user's own
        portable.name = file.getFileNameWithoutExtension().toStdString();
        const auto folder = file.getParentDirectory();
        for (auto& p : portable.pads)
        {
            p.output = drums::ownOutput;   // mixer channels belong to the song
            for (auto& l : p.layers)
                if (const auto sample = juce::File::createFileWithoutCheckingPath (utf8 (l.file)); ! l.file.empty() && sample.isAChildOf (folder))
                    l.file = sample.getRelativePathFrom (folder).replaceCharacter ('\\', '/').toStdString();
        }
        if (! folder.createDirectory())
            return core::Result::failure ("Cannot make the folder " + folder.getFullPathName().toStdString());
        juce::TemporaryFile temp (file);
        if (! temp.getFile().replaceWithText (juce::JSON::toString (toVar (portable)), false, false, "\n") || ! temp.overwriteTargetFileWithTemporary())
            return core::Result::failure ("Cannot write " + file.getFullPathName().toStdString());
        return core::Result::success();
    }

    std::optional<drums::Kit> load (const juce::File& file, juce::String& error)
    {
        if (! file.existsAsFile() || file.getSize() > largestKitFile)
        {
            error = "Cannot read " + file.getFileName();
            return std::nullopt;
        }
        const auto root = juce::JSON::parse (file);
        if (! root["pads"].isArray())
        {
            error = file.getFileName() + " is not a Mr Drummer kit";
            return std::nullopt;
        }
        if (num (root["version"], 1) > kitVersion)
        {
            error = file.getFileName() + " was saved by a newer Music Studio";
            return std::nullopt;
        }
        auto kit = fromVar (root);
        for (auto& p : kit.pads)
        {
            p.output = drums::ownOutput;
            for (auto& l : p.layers)
                if (! l.file.empty() && ! isFullPath (utf8 (l.file)))
                    l.file = file.getParentDirectory().getChildFile (utf8 (l.file)).getFullPathName().toStdString();
        }
        return kit;
    }
}
