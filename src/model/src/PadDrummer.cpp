#include "ms/model/PadDrummer.h"
#include "ms/model/Project.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <set>

namespace ms::model::drummer
{
    namespace
    {
        // Pad colours: indices into the look's seven content colours.
        constexpr int violet = 0, lavender = 1, blue = 2, cyan = 3, green = 4, amber = 5, rose = 6;

        /** Bank A, pad 1 (bottom left) to 16 (top right), then bank B. The order is the pad order
            of the MPC family and of the kit the owner plays; the notes are noteLayouts() "mpc". */
        struct Slot
        {
            const char* part;
            const char* name;
            int gmNote;   ///< the General MIDI drum that sounds
        };
        constexpr std::array<Slot, static_cast<size_t> (padCount)> slots { {
            { "sideStick", "Side Stick", 37 }, { "kick", "Kick Drum", 36 }, { "closedHat", "Closed Hat", 42 }, { "tambourine", "Tambourine", 54 },
            { "snare", "Snare 1", 38 }, { "snare2", "Snare 2", 40 }, { "openHat", "Open Hi-Hat", 46 }, { "pedalHat", "Pedal Hi-Hat", 44 },
            { "highTom", "Hi Tom", 48 }, { "midTom", "Mid Tom", 47 }, { "lowTom", "Lo Tom", 45 }, { "floorTom", "Floor Tom", 43 },
            { "crash", "Crash", 49 }, { "crash2", "Lite Crash", 57 }, { "ride", "Lite Ride", 51 }, { "rideBell", "Ride Bell", 53 },

            { "tambourine", "Tambourine 2", 54 }, { "shaker", "Cabasa", 69 }, { "triangle", "Open Triangle", 81 }, { "triangle", "Mute Triangle", 80 },
            { "timbale", "Hi Timbale", 65 }, { "timbale", "Lo Timbale", 66 }, { "woodblock", "Hi Woodblock", 76 }, { "woodblock", "Lo Woodblock", 77 },
            { "cowbell", "Cowbell", 56 }, { "conga", "Mute Conga", 62 }, { "conga", "Open Conga", 63 }, { "conga", "Low Conga", 64 },
            { "guiro", "Short Guiro", 73 }, { "guiro", "Long Guiro", 74 }, { "clave", "Claves", 75 }, { "clap", "Hand Clap", 39 } } };

        constexpr std::array<int, static_cast<size_t> (padCount)> mpcNotes {
            37, 36, 42, 82, 40, 38, 46, 44, 48, 47, 45, 43, 49, 55, 51, 53,
            54, 69, 81, 80, 65, 66, 76, 77, 56, 62, 63, 64, 73, 74, 71, 39 };

        /** The velocity zones of the four strikes: soft hits get most of the range, as a hand plays. */
        struct Zone { int low, high, strike; };
        constexpr std::array<Zone, 4> zones { { { 1, 83, 58 }, { 84, 105, 92 }, { 106, 121, 112 }, { 122, 127, 127 } } };

        void addLayers (Pad& pad, const std::string& stem)
        {
            for (const auto& z : zones)
            {
                Layer l;
                l.sound = stem + ":" + std::to_string (z.strike);
                l.lowVelocity = z.low;
                l.highVelocity = z.high;
                pad.layers.push_back (std::move (l));
            }
        }

        void choke (Kit& kit)
        {
            // Every hat silences the ringing open hat; the hats never cut a cymbal or a drum.
            for (auto& pad : kit.pads)
                if (pad.part == "closedHat" || pad.part == "pedalHat" || pad.part == "openHat")
                {
                    pad.cut = 1;
                    pad.cutBy = 1;
                }
        }

        Kit gmKit (const char* id, const char* name, int program)
        {
            Kit kit;
            kit.preset = id;
            kit.name = name;
            for (int i = 0; i < padCount; ++i)
            {
                const auto& s = slots[static_cast<size_t> (i)];
                auto pad = emptyPad (i, mpcNotes[static_cast<size_t> (i)]);
                pad.part = s.part;
                pad.name = s.name;
                pad.colour = findPart (s.part)->colour;
                addLayers (pad, "gm:" + std::to_string (program) + ":" + std::to_string (s.gmNote));
                kit.pads.push_back (std::move (pad));
            }
            choke (kit);
            return kit;
        }

        /** A pad of one of the app's own voices instead of a General MIDI drum. */
        struct Voice { int pad; const char* part; const char* name; const char* stem; float pitch = 0.0f; float volume = 0.8f; };

        Kit voiceKit (const char* id, const char* name, int program, std::initializer_list<Voice> voices)
        {
            auto kit = gmKit (id, name, program);
            for (const auto& v : voices)
            {
                auto& pad = kit.pads[static_cast<size_t> (v.pad - 1)];
                pad.part = v.part;
                pad.name = v.name;
                pad.colour = findPart (v.part)->colour;
                pad.pitch = v.pitch;
                pad.volume = v.volume;
                pad.cut = pad.cutBy = 0;
                pad.layers.clear();
                addLayers (pad, std::string ("voice:") + v.stem);
            }
            choke (kit);
            return kit;
        }

        int number (std::string_view text, int fallback)
        {
            int value = fallback;
            const auto r = std::from_chars (text.data(), text.data() + text.size(), value);
            return r.ec == std::errc() && r.ptr == text.data() + text.size() ? value : fallback;
        }

        /** Pairs every pad of `from` with one pad of `to`, each used once: the same drum first, by name
            and then by what it is, on the same pad where there is a choice. Returns indices into `to`. */
        std::vector<int> matchPads (const std::vector<Pad>& from, const std::vector<Pad>& to)
        {
            std::vector<int> place (from.size(), -1);
            std::vector<bool> used (std::max (from.size(), to.size()), false);
            const auto pass = [&] (bool samePad, auto&& fits)
            {
                for (size_t i = 0; i < from.size(); ++i)
                    for (size_t j = samePad ? i : 0; j < (samePad ? i + 1 : used.size()) && place[i] < 0; ++j)
                        if (! used[j] && fits (i, j))
                        {
                            place[i] = static_cast<int> (j);
                            used[j] = true;
                        }
            };
            const auto samePart = [&] (size_t i, size_t j) { return j < to.size() && from[i].part == to[j].part; };
            const auto sameDrum = [&] (size_t i, size_t j) { return samePart (i, j) && from[i].name == to[j].name; };
            const auto known = [&] (size_t i, size_t j) { return samePart (i, j) && from[i].part != "other"; };
            const auto any = [] (size_t, size_t) { return true; };
            pass (true, sameDrum);
            pass (false, sameDrum);
            pass (true, samePart);
            pass (false, known);
            pass (true, any);
            pass (false, any);
            return place;
        }

        /** Gives this instrument's written notes the keys in `moved` (old -> new). Returns how many changed. */
        int moveWritten (Project& song, std::uint64_t instrumentId, const std::map<int, int>& moved)
        {
            int count = 0;
            for (auto& pattern : song.patterns)
                if (const auto it = pattern.notes.find (instrumentId); it != pattern.notes.end())
                    for (auto& n : it->second)
                        if (const auto m = moved.find (n.key); m != moved.end() && m->second != n.key)
                        {
                            n.key = m->second;
                            ++count;
                        }
            return count;
        }

        float finite (float v, float lo, float hi, float fallback) noexcept
        {
            return std::isfinite (v) ? std::clamp (v, lo, hi) : fallback;
        }
    }

    const std::vector<Part>& parts()
    {
        static const std::vector<Part> list {
            { "kick", "Kick", "kick", rose, 36 },
            { "snare", "Snare", "snare", blue, 38 },
            { "snare2", "Second snare", "snare", blue, 40 },
            { "sideStick", "Side stick", "snare", blue, 37 },
            { "clap", "Clap", "clap", violet, 39 },
            { "closedHat", "Closed hi-hat", "closed-hi-hat", green, 42 },
            { "pedalHat", "Pedal hi-hat", "closed-hi-hat", green, 44 },
            { "openHat", "Open hi-hat", "open-hi-hat", green, 46 },
            { "highTom", "High tom", "rack-tom", amber, 48 },
            { "midTom", "Mid tom", "rack-tom", amber, 47 },
            { "lowTom", "Low tom", "rack-tom", amber, 45 },
            { "floorTom", "Floor tom", "floor-tom", amber, 43 },
            { "crash", "Crash", "crash", cyan, 49 },
            { "crash2", "Second crash", "crash", cyan, 57 },
            { "ride", "Ride", "ride", cyan, 51 },
            { "rideBell", "Ride bell", "ride", cyan, 53 },
            { "tambourine", "Tambourine", "tambourine", amber, 54 },
            { "shaker", "Shaker", "shaker", lavender, 70 },
            { "cowbell", "Cowbell", "drum-kit", lavender, 56 },
            { "conga", "Conga", "floor-tom", lavender, 63 },
            { "timbale", "Timbale", "rack-tom", lavender, 65 },
            { "woodblock", "Woodblock", "drum-kit", lavender, 76 },
            { "clave", "Claves", "drum-kit", lavender, 75 },
            { "guiro", "Guiro", "shaker", lavender, 73 },
            { "triangle", "Triangle", "tambourine", lavender, 81 },
            { "other", "Other sound", "drum-kit", violet, 60 } };
        return list;
    }

    const Part* findPart (std::string_view id) noexcept
    {
        for (const auto& p : parts())
            if (id == p.id)
                return &p;
        return nullptr;
    }

    const std::vector<KitPreset>& kitPresets()
    {
        static const std::vector<KitPreset> list {
            { "studio", "Studio Kit", "Recorded acoustic drums, dry and close. The everyday kit." },
            { "room", "Room Kit", "The same kind of drums with the room around them." },
            { "power", "Power Kit", "Big, heavy drums for rock and anthems." },
            { "jazz", "Jazz Kit", "Lighter, more open drums." },
            { "brush", "Brush Kit", "Snares played with brushes; ballads and soft songs." },
            { "electronic", "Electronic Kit", "Punchy electronic drums." },
            { "eight", "Eight-O Kit", "Classic drum machine: long boom, ticking hats." },
            { "dance", "Dance Kit", "Tight club drums." },
            { "hiphop", "Hip-Hop Sub Kit", "The app's own deep sub kick, clap snare and crisp hats." },
            { "lofi", "Lo-Fi Kit", "The app's own soft, round drums for mellow beats." },
            { "empty", "Empty", "No sounds. Drop your own samples on the pads." } };
        return list;
    }

    Pad emptyPad (int index, int note)
    {
        Pad pad;
        pad.name = "Pad " + std::to_string (index % padsPerBank + 1);
        pad.part = "other";
        pad.colour = (index / 4) % colourCount;
        pad.note = std::clamp (note, 0, 127);
        return pad;
    }

    Kit makeKit (std::string_view id)
    {
        if (id == "room")       return gmKit ("room", "Room Kit", 8);
        if (id == "power")      return gmKit ("power", "Power Kit", 16);
        if (id == "electronic") return gmKit ("electronic", "Electronic Kit", 24);
        if (id == "eight")      return gmKit ("eight", "Eight-O Kit", 25);
        if (id == "dance")      return gmKit ("dance", "Dance Kit", 26);
        if (id == "jazz")       return gmKit ("jazz", "Jazz Kit", 32);
        if (id == "brush")      return gmKit ("brush", "Brush Kit", 40);
        if (id == "hiphop")
            return voiceKit ("hiphop", "Hip-Hop Sub Kit", 25, {
                { 1, "sideStick", "Rim", "snare:rim" }, { 2, "kick", "Sub Kick", "kick:808" }, { 3, "closedHat", "Closed Hat", "hat:standard" },
                { 5, "snare", "Clap Snare", "snare:clap" }, { 6, "snare2", "Tight Snare", "snare:tight" }, { 7, "openHat", "Open Hat", "openHat:standard" },
                { 8, "pedalHat", "Pedal Hat", "hat:pedal" }, { 9, "kick", "Punch Kick", "kick:909" }, { 32, "clap", "Clap", "clap:standard" } });
        if (id == "lofi")
            return voiceKit ("lofi", "Lo-Fi Kit", 40, {
                { 1, "sideStick", "Soft Rim", "snare:rim", -3.0f }, { 2, "kick", "Round Kick", "kick:vintage" }, { 3, "closedHat", "Dusty Hat", "hat:standard", -4.0f, 0.65f },
                { 4, "shaker", "Shaker", "hat:shaker" }, { 5, "snare", "Warm Snare", "snare:fat", -2.0f }, { 6, "snare2", "Brush Snare", "snare:brush" },
                { 7, "openHat", "Open Hat", "openHat:standard", -4.0f, 0.65f }, { 8, "pedalHat", "Pedal Hat", "hat:pedal", -3.0f } });
        if (id == "empty")
        {
            Kit kit;
            kit.preset = "empty";
            kit.name = "Empty";
            for (int i = 0; i < padCount; ++i)
                kit.pads.push_back (emptyPad (i, mpcNotes[static_cast<size_t> (i)]));
            return kit;
        }
        return gmKit ("studio", "Studio Kit", 0);
    }

    void changeSounds (Kit& kit, const Kit& sounds)
    {
        const auto before = kit.pads;
        // Where the user's pads sit in the starter kit they came from: that is the order to keep.
        const auto place = matchPads (before, makeKit (kit.preset).pads);
        kit = sounds;
        for (size_t i = 0; i < kit.pads.size() && i < before.size(); ++i)
        {
            if (const auto from = static_cast<size_t> (place[i]); from < sounds.pads.size())
                kit.pads[i] = sounds.pads[from];
            kit.pads[i].note = before[i].note;
            kit.pads[i].output = before[i].output;
        }
    }

    int loadKit (Project& song, std::uint64_t instrumentId, const Kit& loaded)
    {
        auto* inst = song.findInstrument (instrumentId);
        if (inst == nullptr || ! inst->drummer)
            return 0;
        const auto before = inst->drummer->pads;
        auto kit = loaded;
        sanitise (kit);
        const auto place = matchPads (before, kit.pads);
        std::map<int, int> moved;
        for (size_t i = 0; i < before.size() && i < kit.pads.size(); ++i)
        {
            const auto to = static_cast<size_t> (place[i]);
            kit.pads[i].note = before[i].note;
            kit.pads[to].output = before[i].output;
            moved.emplace (before[i].note, before[to].note);
        }
        *inst->drummer = std::move (kit);
        return moveWritten (song, instrumentId, moved);
    }

    bool parseFactorySound (std::string_view id, FactorySound& out)
    {
        std::vector<std::string_view> fields;
        for (size_t from = 0;;)
        {
            const auto colon = id.find (':', from);
            fields.push_back (id.substr (from, colon == std::string_view::npos ? colon : colon - from));
            if (colon == std::string_view::npos)
                break;
            from = colon + 1;
        }
        if (fields.size() != 4)
            return false;
        out = {};
        out.strike = number (fields[3], 0);
        if (out.strike < 1 || out.strike > 127)
            return false;
        if (fields[0] == "gm")
        {
            out.gm = true;
            out.kit = number (fields[1], -1);
            out.note = number (fields[2], -1);
            return out.kit >= 0 && out.kit <= 127 && out.note >= 0 && out.note <= 127;
        }
        if (fields[0] != "voice")
            return false;
        out.kind = std::string (fields[1]);
        out.style = std::string (fields[2]);
        const auto kind = instrumentKindFromString (out.kind);
        return kind.has_value() && isDrum (*kind);
    }

    const std::vector<NoteLayout>& noteLayouts()
    {
        static const std::vector<NoteLayout> list {
            { "mpc", "AKAI pads (MPC order)", "The usual AKAI drum pad notes: pad 1 is note 37, pad 2 is 36. On an 8-pad AKAI, bank A plays pads 1 to 8 and bank B pads 9 to 16." },
            { "chromatic", "Arturia KeyLab, or counting up", "Pad 1 is note 36, pad 2 is 37 and so on, bottom row first: the notes of Arturia KeyLab Essential pads and many others." },
            { "gm", "General MIDI drums", "Every pad gets the standard note of its drum, for MIDI drum files and electronic kits." } };
        return list;
    }

    std::vector<int> layoutNotes (std::string_view id)
    {
        std::vector<int> notes;
        if (id == "mpc")
            notes.assign (mpcNotes.begin(), mpcNotes.end());
        else if (id == "chromatic")
            for (int i = 0; i < padCount; ++i)
                notes.push_back (36 + i);
        else if (id == "gm")
        {
            for (const auto& s : slots)
                notes.push_back (s.gmNote);
            notes[16] = 70;   // the second tambourine: pad 4 already has the tambourine's note
        }
        return notes;
    }

    std::vector<int> notesOf (const Kit& kit)
    {
        std::vector<int> notes;
        for (const auto& p : kit.pads)
            notes.push_back (p.note);
        return notes;
    }

    int padForNote (const Kit& kit, int note) noexcept
    {
        for (size_t i = 0; i < kit.pads.size(); ++i)
            if (kit.pads[i].note == note)
                return static_cast<int> (i);
        return -1;
    }

    int padForPart (const Kit& kit, std::string_view part) noexcept
    {
        auto exact = [&kit] (std::string_view wanted)
        {
            for (size_t i = 0; i < kit.pads.size(); ++i)
                if (kit.pads[i].part == wanted && ! kit.pads[i].layers.empty())
                    return static_cast<int> (i);
            return -1;
        };
        if (const auto i = exact (part); i >= 0)
            return i;
        static constexpr std::array<std::pair<std::string_view, std::string_view>, 24> standIns { {
            { "snare", "snare2" }, { "snare", "clap" }, { "snare2", "snare" }, { "clap", "snare" }, { "sideStick", "snare" },
            { "closedHat", "pedalHat" }, { "pedalHat", "closedHat" }, { "openHat", "closedHat" }, { "closedHat", "shaker" },
            { "highTom", "midTom" }, { "midTom", "lowTom" }, { "lowTom", "floorTom" }, { "floorTom", "lowTom" }, { "midTom", "highTom" },
            { "crash", "crash2" }, { "crash2", "crash" }, { "ride", "closedHat" }, { "rideBell", "ride" },
            { "shaker", "closedHat" }, { "tambourine", "shaker" }, { "conga", "lowTom" }, { "clave", "sideStick" },
            { "woodblock", "sideStick" }, { "cowbell", "rideBell" } } };
        for (const auto& [from, to] : standIns)
            if (from == part)
                if (const auto i = exact (to); i >= 0)
                    return i;
        return -1;
    }

    int stepNote (const Kit& kit) noexcept
    {
        const auto kick = padForPart (kit, "kick");
        return kick >= 0 ? kit.pads[static_cast<size_t> (kick)].note : kit.pads.empty() ? 36 : kit.pads.front().note;
    }

    std::vector<int> learnNotes (const Kit& kit, int firstPad, const std::vector<int>& learned)
    {
        const auto before = notesOf (kit);
        auto notes = before;
        const auto total = static_cast<int> (notes.size());
        const auto isLearned = [&] (int pad) { return pad >= firstPad && pad < firstPad + static_cast<int> (learned.size()); };
        for (int i = 0; i < total; ++i)
            if (isLearned (i))
                notes[static_cast<size_t> (i)] = std::clamp (learned[static_cast<size_t> (i - firstPad)], 0, 127);

        const auto used = [&] (int note) { return std::find (notes.begin(), notes.end(), note) != notes.end(); };
        for (int i = 0; i < total; ++i)
        {
            auto& mine = notes[static_cast<size_t> (i)];
            if (isLearned (i) || std::find (learned.begin(), learned.end(), mine) == learned.end())
                continue;
            int spare = -1;
            for (int j = std::max (0, firstPad); j < total && isLearned (j) && spare < 0; ++j)
                if (const auto old = before[static_cast<size_t> (j)]; ! used (old))
                    spare = old;
            for (int note = 36; note < 128 && spare < 0; ++note)
                if (! used (note))
                    spare = note;
            if (spare >= 0)
                mine = spare;
        }
        return notes;
    }

    int setPadNotes (Project& song, std::uint64_t instrumentId, const std::vector<int>& notes)
    {
        auto* inst = song.findInstrument (instrumentId);
        if (inst == nullptr || ! inst->drummer)
            return 0;
        std::map<int, int> moved;   // old note -> new note; the first pad on a note decides
        auto& pads = inst->drummer->pads;
        for (size_t i = 0; i < pads.size() && i < notes.size(); ++i)
        {
            const auto to = std::clamp (notes[i], 0, 127);
            moved.emplace (pads[i].note, to);
            pads[i].note = to;
        }
        return moveWritten (song, instrumentId, moved);
    }

    int swapPads (Project& song, std::uint64_t instrumentId, int a, int b)
    {
        auto* inst = song.findInstrument (instrumentId);
        if (inst == nullptr || ! inst->drummer || a == b || std::min (a, b) < 0
            || std::max (a, b) >= static_cast<int> (inst->drummer->pads.size()))
            return 0;
        auto& kit = *inst->drummer;
        auto& first = kit.pads[static_cast<size_t> (a)];
        auto& second = kit.pads[static_cast<size_t> (b)];
        // A note that several pads share belongs to the first of them.
        std::map<int, int> moved;
        if (padForNote (kit, first.note) == a)
            moved.emplace (first.note, second.note);
        if (padForNote (kit, second.note) == b)
            moved.emplace (second.note, first.note);
        std::swap (first, second);
        std::swap (first.note, second.note);
        return moveWritten (song, instrumentId, moved);
    }

    void spreadEven (Pad& pad)
    {
        const auto n = static_cast<int> (pad.layers.size());
        for (int i = 0; i < n; ++i)
        {
            pad.layers[static_cast<size_t> (i)].lowVelocity = 1 + i * 127 / n;
            pad.layers[static_cast<size_t> (i)].highVelocity = (i + 1) * 127 / n;
        }
    }

    void setLayerRange (Pad& pad, int layer, int low, int high)
    {
        const auto n = static_cast<int> (pad.layers.size());
        if (layer < 0 || layer >= n)
            return;
        auto& mine = pad.layers[static_cast<size_t> (layer)];
        const auto oldLow = mine.lowVelocity, oldHigh = mine.highVelocity;
        low = std::clamp (low, 1, 127);
        high = std::clamp (high, low, 127);

        if (pad.lockLayers)
        {
            // Neighbours are the layers that touched this one; each keeps at least one velocity.
            Layer* below = nullptr;
            Layer* above = nullptr;
            for (int i = 0; i < n; ++i)
            {
                if (i == layer)
                    continue;
                auto& other = pad.layers[static_cast<size_t> (i)];
                if (other.highVelocity == oldLow - 1) below = &other;
                if (other.lowVelocity == oldHigh + 1) above = &other;
            }
            if (below != nullptr)
            {
                low = std::max (low, below->lowVelocity + 1);
                below->highVelocity = low - 1;
            }
            if (above != nullptr)
            {
                high = std::min (high, above->highVelocity - 1);
                above->lowVelocity = high + 1;
            }
            high = std::max (high, low);
        }
        mine.lowVelocity = low;
        mine.highVelocity = high;
    }

    std::vector<int> layersAt (const Pad& pad, int velocity)
    {
        std::vector<int> out;
        for (size_t i = 0; i < pad.layers.size(); ++i)
            if (velocity >= pad.layers[i].lowVelocity && velocity <= pad.layers[i].highVelocity && ! pad.layers[i].empty())
                out.push_back (static_cast<int> (i));
        return out;
    }

    void addSamples (Pad& pad, const std::vector<std::string>& paths, bool replace)
    {
        if (paths.empty())
            return;
        const bool builtInOnly = std::all_of (pad.layers.begin(), pad.layers.end(), [] (const Layer& l) { return l.file.empty(); });
        if (replace || builtInOnly)
            pad.layers.clear();
        const auto room = static_cast<size_t> (maxLayers) - std::min (static_cast<size_t> (maxLayers), pad.layers.size());
        for (size_t i = 0; i < paths.size() && i < room; ++i)
        {
            Layer l;
            l.file = paths[i];
            pad.layers.push_back (std::move (l));
        }
        spreadEven (pad);
    }

    float bendCurve (float x, float bend) noexcept
    {
        x = std::clamp (x, 0.0f, 1.0f);
        if (std::abs (bend) < 1.0e-3f)
            return x;
        const auto k = std::clamp (bend, -1.0f, 1.0f) * 6.0f;
        return (1.0f - std::exp (-k * x)) / (1.0f - std::exp (-k));
    }

    void sanitise (Kit& kit)
    {
        if (static_cast<int> (kit.pads.size()) > padCount)
            kit.pads.resize (static_cast<size_t> (padCount));
        while (static_cast<int> (kit.pads.size()) < padCount)
            kit.pads.push_back (emptyPad (static_cast<int> (kit.pads.size()), mpcNotes[kit.pads.size()]));
        auto fixEnvelope = [] (Envelope& e)
        {
            const Envelope def;
            e.attack = finite (e.attack, 0.0f, 5.0f, def.attack);
            e.decay = finite (e.decay, 0.0f, 10.0f, def.decay);
            e.sustain = finite (e.sustain, 0.0f, 1.0f, def.sustain);
            e.release = finite (e.release, 0.0f, 10.0f, def.release);
            e.attackBend = finite (e.attackBend, -1.0f, 1.0f, 0.0f);
            e.decayBend = finite (e.decayBend, -1.0f, 1.0f, 0.0f);
            e.releaseBend = finite (e.releaseBend, -1.0f, 1.0f, 0.0f);
            e.amount = finite (e.amount, -1.0f, 1.0f, def.amount);
        };
        for (auto& p : kit.pads)
        {
            p.colour = std::clamp (p.colour, 0, colourCount - 1);
            p.note = std::clamp (p.note, 0, 127);
            p.volume = finite (p.volume, 0.0f, 1.25f, 0.8f);
            p.pan = finite (p.pan, -1.0f, 1.0f, 0.0f);
            p.pitch = finite (p.pitch, -24.0f, 24.0f, 0.0f);
            p.cut = std::clamp (p.cut, 0, maxChokeGroup);
            p.cutBy = std::clamp (p.cutBy, 0, maxChokeGroup);
            p.output = std::max (p.output, ownOutput);
            fixEnvelope (p.volumeEnv);
            fixEnvelope (p.panEnv);
            if (static_cast<int> (p.layers.size()) > maxLayers)
                p.layers.resize (static_cast<size_t> (maxLayers));
            for (auto& l : p.layers)
            {
                l.volume = finite (l.volume, 0.0f, 1.25f, 1.0f);
                l.pan = finite (l.pan, -1.0f, 1.0f, 0.0f);
                l.tune = finite (l.tune, -12.0f, 12.0f, 0.0f);
                l.lowVelocity = std::clamp (l.lowVelocity, 1, 127);
                l.highVelocity = std::clamp (l.highVelocity, l.lowVelocity, 127);
            }
        }
    }

    // --------------------------------------------------------------------------------
    const std::vector<Beat>& beats()
    {
        static const std::vector<Beat> list {
            { "boom-bap", "Boom bap", "Hip-hop", 90, {
                { "kick",      "X.....x...X....." }, { "snare",     "....X.......X..o" },
                { "closedHat", "x.x.x.x.x.x.x.x." }, { "openHat",   "..............o." } } },
            { "trap", "Trap", "Hip-hop", 140, {
                { "kick",      "X.....x....x........X.x........." }, { "snare", "........X...............X......." },
                { "closedHat", "x.x.x.x.x.x.xxxxx.x.x.x.x.xxx.x." }, { "openHat", "..............................o." } } },
            { "drill", "Drill", "Hip-hop", 142, {
                { "kick",      "X.....x.........X..x......x....." }, { "snare", "........X.................X....." },
                { "closedHat", "x..x..x.x..x..x.x..x..x.x..xx.x." }, { "sideStick", "...........o..................o." } } },
            { "lofi", "Lazy lo-fi", "Hip-hop", 78, {
                { "kick",      "X......x..x....." }, { "snare",     "....x.......x..." },
                { "closedHat", "x.o.x.o.x.o.x.o." }, { "shaker",    "..o...o...o...o." } } },
            { "pop", "Straight pop", "Pop & R&B", 110, {
                { "kick",      "X.......X.x....." }, { "snare",     "....X.......X..." },
                { "closedHat", "X.x.X.x.X.x.X.x." } } },
            { "rnb", "R&B pocket", "Pop & R&B", 84, {
                { "kick",      "X..x......x..o.." }, { "snare",     "....X..o.o..X..." },
                { "closedHat", "x.xxx.x.x.xxx.x." }, { "sideStick", "..........o....." } } },
            { "ballad", "Ballad, side stick", "Pop & R&B", 72, {
                { "kick",      "X.......x.x....." }, { "sideStick", "....X.......X..." },
                { "closedHat", "x.o.x.o.x.o.x.o." } } },
            { "ballad-lift", "Ballad chorus", "Pop & R&B", 72, {
                { "crash",     "X..............." }, { "kick",      "X..x....X.x....." }, { "snare", "....X.......X..." },
                { "ride",      "..x.x.x.X.x.x.x." }, { "tambourine", "....x.......x..." } } },
            { "house", "House", "Dance", 124, {
                { "kick",      "X...X...X...X..." }, { "clap",      "....X.......X..." },
                { "closedHat", "x.o.x.o.x.o.x.o." }, { "openHat",   "..x...x...x...x." } } },
            { "disco", "Disco", "Dance", 118, {
                { "kick",      "X...X...X...X..." }, { "snare",     "....X.......X..." },
                { "closedHat", "xx.xxx.xxx.xxx.x" }, { "openHat",   "..x...x...x...x." } } },
            { "reggaeton", "Reggaeton", "Dance", 95, {
                { "kick",      "X...X...X...X..." }, { "snare",     "...x..x....x..x." },
                { "closedHat", "x.x.x.x.x.x.x.x." } } },
            { "afro", "Afro groove", "Dance", 105, {
                { "kick",      "X.....x.x......." }, { "sideStick", "X..x..x...x.x..." },
                { "shaker",    "X.xxX.xxX.xxX.xx" }, { "conga",     "......x.......xx" } } },
            { "rock", "Rock eights", "Rock & soul", 120, {
                { "kick",      "X.......X.X....." }, { "snare",     "....X.......X..." },
                { "closedHat", "X.x.X.x.X.x.X.x." } } },
            { "halftime", "Half-time rock", "Rock & soul", 140, {
                { "crash",     "X..............................." }, { "kick",  "X.....x...X.....X..X......X....." },
                { "snare",     "........X...............X......." }, { "ride",  "....X...X...X...X...X...X...X..." } } },
            { "funk", "Tight funk", "Rock & soul", 102, {
                { "kick",      "X.x.......X..x.." }, { "snare",     "....X..o.o..X..o" },
                { "closedHat", "X.x.X.x.X.x.X..." }, { "openHat",   "..............x." } } },
            { "tom-build", "Tom build-up", "Rock & soul", 120, {
                { "kick",      "X...X...X...X..." }, { "highTom",   "x.xx............" }, { "midTom", "....x.xx........" },
                { "lowTom",    "........X.XX...." }, { "floorTom",  "............XXXX" } } } };
        return list;
    }

    const Beat* findBeat (std::string_view id) noexcept
    {
        for (const auto& b : beats())
            if (id == b.id)
                return &b;
        return nullptr;
    }

    std::vector<Hit> hitsOf (const Beat& beat, int& steps)
    {
        std::vector<Hit> hits;
        steps = 0;
        for (const auto& row : beat.rows)
        {
            const std::string_view text (row.steps);
            steps = std::max (steps, static_cast<int> (text.size()));
            for (size_t s = 0; s < text.size(); ++s)
            {
                const auto velocity = text[s] == 'X' ? 118 : text[s] == 'x' ? 92 : text[s] == 'o' ? 52 : 0;
                if (velocity > 0)
                    hits.push_back ({ static_cast<double> (s) * beatsPerStep, beatsPerStep, row.part, velocity });
            }
        }
        return hits;
    }

    int writeHits (Project& song, std::uint64_t patternId, std::uint64_t instrumentId, const std::vector<Hit>& hits, int steps)
    {
        auto* pattern = song.findPattern (patternId);
        const auto* inst = song.findInstrument (instrumentId);
        if (pattern == nullptr || inst == nullptr || ! inst->drummer || steps <= 0)
            return 0;
        if (pattern->lengthSteps < steps)
        {
            pattern->lengthSteps = std::min (steps, maxPatternSteps);
            for (auto& [id, lane] : pattern->steps)
                lane.resize (static_cast<size_t> (pattern->lengthSteps), 0);
        }
        pattern->steps.erase (instrumentId);
        std::vector<Note> notes;
        const auto end = pattern->lengthBeats();
        const auto span = steps * beatsPerStep;
        std::set<std::pair<int, long long>> taken;   // two parts can fall on one pad
        for (double from = 0.0; from < end - 1.0e-9; from += span)
            for (const auto& h : hits)
            {
                const auto at = from + h.beat;
                const auto pad = padForPart (*inst->drummer, h.part);
                if (pad < 0 || h.beat < 0.0 || at >= end - 1.0e-9)
                    continue;
                Note n;
                n.key = inst->drummer->pads[static_cast<size_t> (pad)].note;
                if (! taken.emplace (n.key, std::llround (at * 960.0)).second)
                    continue;
                n.id = song.newId();
                n.startBeat = at;
                n.lengthBeats = std::min (h.length, end - at);
                n.velocity = static_cast<float> (std::clamp (h.velocity, 1, 127)) / 127.0f;
                notes.push_back (n);
            }
        std::stable_sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.startBeat < b.startBeat; });
        const auto count = static_cast<int> (notes.size());
        pattern->notes[instrumentId] = std::move (notes);
        return count;
    }

    std::string partForGmNote (int note)
    {
        switch (note)
        {
            case 35: case 36: return "kick";
            case 41: return "floorTom";
            case 50: return "highTom";
            case 52: case 55: case 57: return "crash2";
            case 59: return "ride";
            case 60: case 61: case 62: case 64: return "conga";
            case 66: return "timbale";
            case 69: case 70: case 82: return "shaker";
            case 74: return "guiro";
            case 77: return "woodblock";
            case 80: return "triangle";
            default: break;
        }
        for (const auto& p : parts())
            if (p.gmNote == note && std::string_view (p.id) != "other")
                return p.id;
        return {};
    }
}
