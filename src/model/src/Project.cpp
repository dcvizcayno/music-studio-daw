#include "ms/model/Project.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace ms::model
{
    namespace
    {
        constexpr std::array<std::uint32_t, 10> palette {
            0xff7c5cffu,  // violet
            0xff22c3eeu,  // cyan
            0xff3ddc97u,  // mint
            0xfff5a524u,  // amber
            0xffff5a5fu,  // coral
            0xffe879f9u,  // orchid
            0xff60a5fau,  // sky
            0xffa3e635u,  // lime
            0xfffb923cu,  // tangerine
            0xff94a3b8u   // slate
        };

        constexpr std::array<std::pair<InstrumentKind, const char*>, 8> kindNames { {
            { InstrumentKind::kick, "kick" }, { InstrumentKind::snare, "snare" },
            { InstrumentKind::hat, "hat" },   { InstrumentKind::openHat, "openHat" },
            { InstrumentKind::clap, "clap" }, { InstrumentKind::tom, "tom" },
            { InstrumentKind::synth, "synth" }, { InstrumentKind::plugin, "plugin" } } };
    }

    std::uint32_t paletteColour (int index) noexcept
    {
        const auto n = static_cast<int> (palette.size());
        return palette[static_cast<size_t> (((index % n) + n) % n)];
    }

    const char* toString (InstrumentKind k) noexcept
    {
        for (const auto& [kind, name] : kindNames)
            if (kind == k)
                return name;
        return "synth";
    }

    std::optional<InstrumentKind> instrumentKindFromString (const std::string& s) noexcept
    {
        for (const auto& [kind, name] : kindNames)
            if (s == name)
                return kind;
        return std::nullopt;
    }

    Project::Project()
    {
        mixer.push_back ({ "Master", 1.0f, 0.0f, false, false, {} });
    }

    Instrument* Project::findInstrument (Id id)
    {
        auto it = std::find_if (instruments.begin(), instruments.end(), [id] (const auto& i) { return i.id == id; });
        return it != instruments.end() ? &*it : nullptr;
    }

    const Instrument* Project::findInstrument (Id id) const
    {
        return const_cast<Project*> (this)->findInstrument (id);
    }

    Pattern* Project::findPattern (Id id)
    {
        auto it = std::find_if (patterns.begin(), patterns.end(), [id] (const auto& p) { return p.id == id; });
        return it != patterns.end() ? &*it : nullptr;
    }

    const Pattern* Project::findPattern (Id id) const
    {
        return const_cast<Project*> (this)->findPattern (id);
    }

    Track* Project::findTrack (Id id)
    {
        auto it = std::find_if (tracks.begin(), tracks.end(), [id] (const auto& t) { return t.id == id; });
        return it != tracks.end() ? &*it : nullptr;
    }

    Clip* Project::findClip (Id clipId, Track** owner)
    {
        for (auto& t : tracks)
            for (auto& c : t.clips)
                if (c.id == clipId)
                {
                    if (owner != nullptr)
                        *owner = &t;
                    return &c;
                }
        return nullptr;
    }

    Id Project::addInstrument (std::string name, InstrumentKind kind, std::string pluginPath)
    {
        Instrument inst;
        inst.id = newId();
        inst.name = std::move (name);
        inst.kind = kind;
        inst.pluginPath = std::move (pluginPath);
        inst.colour = paletteColour (static_cast<int> (instruments.size()));

        // Give every instrument its own mixer channel while there is room.
        if (static_cast<int> (mixer.size()) < maxMixerChannels)
        {
            mixer.push_back ({ inst.name, 0.8f, 0.0f, false, false, {} });
            inst.mixerChannel = static_cast<int> (mixer.size()) - 1;
        }
        else
        {
            inst.mixerChannel = 0;
        }

        instruments.push_back (inst);
        changed();
        return inst.id;
    }

    void Project::removeInstrument (Id id)
    {
        instruments.erase (std::remove_if (instruments.begin(), instruments.end(), [id] (const auto& i) { return i.id == id; }),
                           instruments.end());
        for (auto& p : patterns)
        {
            p.steps.erase (id);
            p.notes.erase (id);
        }
        changed();
    }

    Id Project::addPattern (std::string name)
    {
        Pattern p;
        p.id = newId();
        p.name = std::move (name);
        p.colour = paletteColour (static_cast<int> (patterns.size()));
        patterns.push_back (std::move (p));
        changed();
        return patterns.back().id;
    }

    Id Project::addTrack (std::string name)
    {
        Track t;
        t.id = newId();
        t.name = std::move (name);
        t.colour = paletteColour (static_cast<int> (tracks.size()) + 3);
        t.mixerChannel = 0;
        tracks.push_back (std::move (t));
        changed();
        return tracks.back().id;
    }

    Id Project::addPatternClip (Id trackId, Id patternId, double startBeat)
    {
        auto* track = findTrack (trackId);
        const auto* pattern = findPattern (patternId);
        if (track == nullptr || pattern == nullptr)
            return invalidId;

        Clip c;
        c.id = newId();
        c.kind = ClipKind::pattern;
        c.patternId = patternId;
        c.startBeat = std::max (0.0, startBeat);
        c.lengthBeats = pattern->lengthBeats();
        track->clips.push_back (c);
        changed();
        return c.id;
    }

    Id Project::addAudioClip (Id trackId, std::string file, double startBeat, double lengthBeats)
    {
        auto* track = findTrack (trackId);
        if (track == nullptr)
            return invalidId;

        Clip c;
        c.id = newId();
        c.kind = ClipKind::audio;
        c.audioFile = std::move (file);
        c.startBeat = std::max (0.0, startBeat);
        c.lengthBeats = std::max (0.25, lengthBeats);
        track->clips.push_back (c);
        changed();
        return c.id;
    }

    void Project::removeClip (Id clipId)
    {
        for (auto& t : tracks)
            t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(), [clipId] (const auto& c) { return c.id == clipId; }),
                           t.clips.end());
        changed();
    }

    void Project::toggleStep (Id patternId, Id instrumentId, int step)
    {
        auto* p = findPattern (patternId);
        if (p == nullptr || step < 0 || step >= p->lengthSteps)
            return;

        auto& lane = p->steps[instrumentId];
        lane.resize (static_cast<size_t> (p->lengthSteps), 0);
        auto& v = lane[static_cast<size_t> (step)];
        v = v > 0 ? 0 : 100;
        changed();
    }

    Id Project::addNote (Id patternId, Id instrumentId, Note note)
    {
        auto* p = findPattern (patternId);
        if (p == nullptr)
            return invalidId;
        note.id = newId();
        p->notes[instrumentId].push_back (note);
        changed();
        return note.id;
    }

    void Project::removeNote (Id patternId, Id instrumentId, Id noteId)
    {
        auto* p = findPattern (patternId);
        if (p == nullptr)
            return;
        auto& v = p->notes[instrumentId];
        v.erase (std::remove_if (v.begin(), v.end(), [noteId] (const auto& n) { return n.id == noteId; }), v.end());
        changed();
    }

    double Project::contentEndBeat() const noexcept
    {
        double end = beatsPerBar();
        for (const auto& t : tracks)
            for (const auto& c : t.clips)
                end = std::max (end, c.startBeat + c.lengthBeats);
        return end;
    }

    void Project::changed()
    {
        ++currentRevision;
        // Copy so a listener may remove itself while being called.
        const auto snapshot = listeners;
        for (const auto& [handle, fn] : snapshot)
            if (fn)
                fn();
    }

    int Project::addListener (std::function<void()> callback)
    {
        const auto handle = nextListener++;
        listeners[handle] = std::move (callback);
        return handle;
    }

    void Project::removeListener (int handle)
    {
        listeners.erase (handle);
    }

    Project Project::createDemo()
    {
        Project p;
        p.bpm = 92.0;
        p.loopEnabled = true;
        p.loopStartBeat = 0.0;
        p.loopEndBeat = 32.0;

        const auto kick  = p.addInstrument ("Kick", InstrumentKind::kick);
        const auto snare = p.addInstrument ("Snare", InstrumentKind::snare);
        const auto clap  = p.addInstrument ("Clap", InstrumentKind::clap);
        const auto hat   = p.addInstrument ("Hi-hat", InstrumentKind::hat);
        const auto ohat  = p.addInstrument ("Open hat", InstrumentKind::openHat);
        const auto bass  = p.addInstrument ("Sub bass", InstrumentKind::synth);
        const auto keys  = p.addInstrument ("Keys", InstrumentKind::synth);
        p.findInstrument (bass)->preset = "bass";
        p.findInstrument (keys)->preset = "keys";

        auto setSteps = [&p] (Id pattern, Id inst, std::initializer_list<int> on, std::uint8_t vel = 100)
        {
            auto* pat = p.findPattern (pattern);
            auto& lane = pat->steps[inst];
            lane.assign (static_cast<size_t> (pat->lengthSteps), 0);
            for (auto s : on)
                lane[static_cast<size_t> (s)] = vel;
        };

        auto addNotes = [&p] (Id pattern, Id inst, std::initializer_list<std::tuple<double, double, int>> notes, float vel = 0.75f)
        {
            for (const auto& [start, len, key] : notes)
                p.addNote (pattern, inst, Note { invalidId, start, len, key, vel });
        };

        // Pattern 1: beat
        const auto beat = p.addPattern ("Beat");
        setSteps (beat, kick, { 0, 7, 10 });
        setSteps (beat, snare, { 4, 12 });
        setSteps (beat, clap, { 12 }, 70);
        setSteps (beat, hat, { 0, 2, 4, 6, 8, 10, 11, 12, 14 }, 70);
        setSteps (beat, ohat, { 15 }, 60);

        // Pattern 2: bass line (one bar, A minor)
        const auto bassline = p.addPattern ("Bassline");
        p.findPattern (bassline)->lengthSteps = 16;
        addNotes (bassline, bass, { { 0.0, 0.75, 33 }, { 1.5, 0.5, 33 }, { 2.0, 0.75, 36 }, { 3.0, 0.5, 31 }, { 3.5, 0.5, 31 } }, 0.85f);

        // Pattern 3: chords (two bars: Am7 - Fmaj7)
        const auto chords = p.addPattern ("Chords");
        p.findPattern (chords)->lengthSteps = 32;
        addNotes (chords, keys, { { 0.0, 3.5, 57 }, { 0.0, 3.5, 60 }, { 0.0, 3.5, 64 }, { 0.0, 3.5, 67 },
                                  { 4.0, 3.5, 53 }, { 4.0, 3.5, 57 }, { 4.0, 3.5, 60 }, { 4.0, 3.5, 64 } }, 0.55f);

        const auto drums = p.addTrack ("Drums");
        const auto bassTrack = p.addTrack ("Bass");
        const auto keysTrack = p.addTrack ("Keys");
        p.addTrack ("Vocals");

        for (int bar = 0; bar < 8; ++bar)
            p.addPatternClip (drums, beat, bar * 4.0);
        for (int bar = 2; bar < 8; ++bar)
            p.addPatternClip (bassTrack, bassline, bar * 4.0);
        for (int bar = 0; bar < 8; bar += 2)
            p.addPatternClip (keysTrack, chords, bar * 4.0);

        // The demo mixer: a little balance so it sounds good out of the box.
        p.mixer[static_cast<size_t> (p.findInstrument (hat)->mixerChannel)].volume = 0.55f;
        p.mixer[static_cast<size_t> (p.findInstrument (ohat)->mixerChannel)].volume = 0.5f;
        p.mixer[static_cast<size_t> (p.findInstrument (clap)->mixerChannel)].volume = 0.6f;
        p.mixer[static_cast<size_t> (p.findInstrument (keys)->mixerChannel)].volume = 0.55f;
        p.mixer[static_cast<size_t> (p.findInstrument (hat)->mixerChannel)].pan = 0.25f;
        p.mixer[static_cast<size_t> (p.findInstrument (keys)->mixerChannel)].pan = -0.15f;
        p.mixer[0].name = "Master";

        return p;
    }
}
