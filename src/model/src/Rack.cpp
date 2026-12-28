#include "ms/model/Rack.h"
#include "ms/model/Routing.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

namespace ms::model::rack
{
    namespace
    {
        std::string lower (std::string s)
        {
            std::transform (s.begin(), s.end(), s.begin(), [] (unsigned char c) { return static_cast<char> (std::tolower (c)); });
            return s;
        }

        float hueOf (std::uint32_t argb)
        {
            const auto r = static_cast<float> ((argb >> 16) & 0xff) / 255.0f;
            const auto g = static_cast<float> ((argb >> 8) & 0xff) / 255.0f;
            const auto b = static_cast<float> (argb & 0xff) / 255.0f;
            const auto hi = std::max ({ r, g, b }), lo = std::min ({ r, g, b });
            const auto d = hi - lo;
            if (d <= 0.0f)
                return 1.0f;   // greys after the colours
            float h = 0.0f;
            if (hi == r)      h = std::fmod ((g - b) / d, 6.0f);
            else if (hi == g) h = (b - r) / d + 2.0f;
            else              h = (r - g) / d + 4.0f;
            h /= 6.0f;
            return h < 0.0f ? h + 1.0f : h;
        }

        int typeRank (InstrumentKind k)
        {
            switch (k)
            {
                case InstrumentKind::sampler:   return 0;
                case InstrumentKind::synth:
                case InstrumentKind::plucked:
                case InstrumentKind::mrInstrument: return 2;
                case InstrumentKind::soundfont: return 3;
                case InstrumentKind::plugin:    return 4;
                case InstrumentKind::drummer:   return 1;
                default:                        return 1;   // built-in drum voices
            }
        }
    }

    Id clone (Project& song, Id instrumentId)
    {
        const auto it = std::find_if (song.instruments.begin(), song.instruments.end(), [instrumentId] (const Instrument& i) { return i.id == instrumentId; });
        if (it == song.instruments.end())
            return invalidId;

        auto copy = *it;
        copy.id = song.newId();
        copy.solo = false;
        std::set<std::string> names;
        for (const auto& i : song.instruments)
            names.insert (i.name);
        for (int n = 2; n < 1000; ++n)
            if (const auto name = it->name + " #" + std::to_string (n); names.count (name) == 0)
            {
                copy.name = name;
                break;
            }
        song.instruments.insert (std::next (it), copy);
        song.changed();
        return copy.id;
    }

    bool move (Project& song, const std::vector<Id>& ids, int direction)
    {
        auto& list = song.instruments;
        const std::set<Id> chosen (ids.begin(), ids.end());
        bool moved = false;
        if (direction < 0)
        {
            for (size_t i = 1; i < list.size(); ++i)
                if (chosen.count (list[i].id) > 0 && chosen.count (list[i - 1].id) == 0)
                {
                    std::swap (list[i], list[i - 1]);
                    moved = true;
                }
        }
        else
        {
            for (size_t i = list.size(); i-- > 1;)
                if (chosen.count (list[i - 1].id) > 0 && chosen.count (list[i].id) == 0)
                {
                    std::swap (list[i], list[i - 1]);
                    moved = true;
                }
        }
        if (moved)
            song.changed();
        return moved;
    }

    void sort (Project& song, SortBy by)
    {
        auto& list = song.instruments;
        if (by == SortBy::name)
            std::stable_sort (list.begin(), list.end(), [] (const Instrument& a, const Instrument& b) { return lower (a.name) < lower (b.name); });
        else if (by == SortBy::colour)
            std::stable_sort (list.begin(), list.end(), [] (const Instrument& a, const Instrument& b) { return hueOf (a.colour) < hueOf (b.colour); });
        else
            std::stable_sort (list.begin(), list.end(), [] (const Instrument& a, const Instrument& b) { return typeRank (a.kind) < typeRank (b.kind); });
        song.changed();
    }

    int routeToFreeChannels (Project& song, const std::vector<Id>& ids)
    {
        int moved = 0;
        for (const auto id : ids)
        {
            auto* inst = song.findInstrument (id);
            if (inst == nullptr)
                continue;
            const auto before = inst->mixerChannel;
            inst->mixerChannel = 0;   // so its own channel counts as free when only it uses it
            int target = -1;
            for (int c = 1; c < static_cast<int> (song.mixer.size()); ++c)
                if (routing::isUnused (song, c))
                {
                    target = c;
                    break;
                }
            if (target < 0 && static_cast<int> (song.mixer.size()) < Project::maxMixerChannels)
            {
                song.mixer.push_back ({});
                target = static_cast<int> (song.mixer.size()) - 1;
            }
            if (target < 0)
            {
                inst->mixerChannel = before;
                continue;
            }
            inst->mixerChannel = target;
            auto& channel = song.mixer[static_cast<size_t> (target)];
            channel.name = channel.autoName = inst->name;
            if (target != before)
            {
                // A free factory group or return put to another use is no longer that group (ADR-0215).
                channel.factoryId.clear();
                channel.factoryChain = {};
            }
            if (target != before)
                ++moved;
        }
        song.changed();
        return moved;
    }

    void fillEach (Project& song, Id patternId, Id instrumentId, int every)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr || every < 1 || song.findInstrument (instrumentId) == nullptr)
            return;
        auto& lane = p->steps[instrumentId];
        lane.assign (static_cast<size_t> (p->lengthSteps), 0);
        for (size_t s = 0; s < lane.size(); s += static_cast<size_t> (every))
            lane[s] = 100;
        song.changed();
    }

    void rotate (Project& song, Id patternId, Id instrumentId, int direction)
    {
        auto* p = song.findPattern (patternId);
        if (p == nullptr || p->lengthSteps < 2)
            return;
        if (auto it = p->steps.find (instrumentId); it != p->steps.end())
        {
            auto& lane = it->second;
            lane.resize (static_cast<size_t> (p->lengthSteps), 0);
            if (direction < 0)
                std::rotate (lane.begin(), lane.begin() + 1, lane.end());
            else
                std::rotate (lane.rbegin(), lane.rbegin() + 1, lane.rend());
        }
        if (auto it = p->notes.find (instrumentId); it != p->notes.end())
        {
            const auto length = p->lengthBeats();
            for (auto& n : it->second)
            {
                n.startBeat += (direction < 0 ? -1.0 : 1.0) * beatsPerStep;
                if (n.startBeat < -1.0e-9)
                    n.startBeat += length;
                else if (n.startBeat >= length - 1.0e-9)
                    n.startBeat -= length;
            }
        }
        song.changed();
    }

    std::string fileStem (const std::string& path)
    {
        const auto slash = path.find_last_of ("/\\");
        auto name = slash == std::string::npos ? path : path.substr (slash + 1);
        if (const auto dot = name.find_last_of ('.'); dot != std::string::npos && dot > 0)
            name.resize (dot);
        return name;
    }

    bool setSample (Project& song, Id instrumentId, const std::string& path)
    {
        auto* inst = song.findInstrument (instrumentId);
        if (inst == nullptr || inst->kind != InstrumentKind::sampler || path.empty() || inst->sampler.file == path)
            return false;
        const bool autoName = inst->sampler.file.empty() || inst->name == fileStem (inst->sampler.file);
        inst->sampler.file = path;
        if (autoName)
            inst->name = fileStem (path);
        song.changed();
        return true;
    }
}
