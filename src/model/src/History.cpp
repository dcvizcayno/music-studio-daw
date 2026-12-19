#include <ms/model/History.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace ms::model::history
{
    namespace
    {
        std::string number (double v)
        {
            std::ostringstream s;
            s.setf (std::ios::fixed);
            s.precision (std::abs (v - std::round (v)) < 0.05 ? 0 : 1);
            s << v;
            return s.str();
        }

        std::string quoted (const std::string& name, const char* fallback)
        {
            return name.empty() ? std::string (fallback) : name;
        }

        template <typename T, typename Key>
        const T* findBy (const std::vector<T>& list, Key key, Id T::*field)
        {
            const auto it = std::find_if (list.begin(), list.end(), [&] (const T& x) { return x.*field == key; });
            return it == list.end() ? nullptr : &*it;
        }

        /** The first item of `after` that is new, gone or changed against `before` (matched by id). */
        template <typename T>
        struct ListChange
        {
            const T* added = nullptr;
            const T* removed = nullptr;
            const T* changedBefore = nullptr;
            const T* changedAfter = nullptr;
            bool reordered = false;
        };

        template <typename T>
        ListChange<T> compare (const std::vector<T>& before, const std::vector<T>& after)
        {
            ListChange<T> c;
            for (const auto& a : after)
                if (const auto* b = findBy (before, a.id, &T::id); b == nullptr)
                {
                    c.added = &a;
                    return c;
                }
            for (const auto& b : before)
                if (findBy (after, b.id, &T::id) == nullptr)
                {
                    c.removed = &b;
                    return c;
                }
            for (const auto& a : after)
                if (const auto* b = findBy (before, a.id, &T::id); b != nullptr && ! (*b == a))
                {
                    c.changedBefore = b;
                    c.changedAfter = &a;
                    return c;
                }
            c.reordered = before != after;
            return c;
        }

        std::string describePattern (const Pattern& b, const Pattern& a)
        {
            const auto name = quoted (a.name, "a pattern");
            if (b.notes != a.notes)       return "Notes in " + name;
            if (b.steps != a.steps)       return "Steps in " + name;
            if (b.controls != a.controls) return "Events in " + name;
            if (b.lengthSteps != a.lengthSteps) return "Length of " + name;
            if (b.timeSigNumerator != a.timeSigNumerator || b.timeSigDenominator != a.timeSigDenominator)
                return "Time signature of " + name;
            if (b.name != a.name)         return "Rename pattern " + name;
            return "Edit pattern " + name;
        }

        std::string describeTrack (const Track& b, const Track& a)
        {
            const auto name = quoted (a.name, "a track");
            if (b.clips.size() < a.clips.size()) return "Add clip on " + name;
            if (b.clips.size() > a.clips.size()) return "Delete clip on " + name;
            if (b.clips != a.clips)              return "Clips on " + name;
            if (b.takeGroups != a.takeGroups)    return "Takes on " + name;
            if (b.launchSlots != a.launchSlots)  return "Launcher slots on " + name;
            if (b.name != a.name)                return "Rename track " + name;
            if (b.muted != a.muted || b.solo != a.solo) return "Mute or solo " + name;
            return "Edit track " + name;
        }

        std::string describeTracks (const std::vector<Track>& before, const std::vector<Track>& after)
        {
            const auto c = compare (before, after);
            if (c.added != nullptr)   return "Add track " + quoted (c.added->name, "");
            if (c.removed != nullptr) return "Delete track " + quoted (c.removed->name, "");
            if (c.changedAfter != nullptr)
            {
                // A clip moved from one track to another changes two tracks: say "Move clip".
                size_t changedTracks = 0;
                for (const auto& a : after)
                    if (const auto* b = findBy (before, a.id, &Track::id); b != nullptr && ! (*b == a))
                        ++changedTracks;
                if (changedTracks > 1)
                    return "Clips on several tracks";
                return describeTrack (*c.changedBefore, *c.changedAfter);
            }
            return "Track order";
        }

        std::string describeMixer (const std::vector<MixerChannel>& before, const std::vector<MixerChannel>& after)
        {
            if (before.size() != after.size())
                return before.size() < after.size() ? "Add mixer channel" : "Remove mixer channel";
            for (size_t i = 0; i < after.size(); ++i)
            {
                const auto& b = before[i];
                const auto& a = after[i];
                if (b == a)
                    continue;
                const auto name = i == 0 ? std::string ("master") : quoted (a.name, "a mixer channel");
                if (b.effects.size() < a.effects.size()) return "Add effect on " + name;
                if (b.effects.size() > a.effects.size()) return "Remove effect on " + name;
                if (b.effects != a.effects)              return "Effects on " + name;
                if (b.volume != a.volume)                return "Volume of " + name;   // NOLINT: exact compare finds any change
                if (b.pan != a.pan)                      return "Pan of " + name;      // NOLINT
                if (b.sends != a.sends)                  return "Sends of " + name;
                if (b.muted != a.muted || b.solo != a.solo) return "Mute or solo " + name;
                if (b.name != a.name)                    return "Rename " + name;
                if (b.routingLayout != a.routingLayout || b.graphX != a.graphX || b.graphY != a.graphY)
                    return "Arrange routing layout";
                return "Mixer: " + name;
            }
            return "Mixer";
        }
    }

    std::string describe (const Project& before, const Project& after)
    {
        if (std::abs (before.bpm - after.bpm) > 1.0e-9)
            return "Tempo " + number (after.bpm) + " BPM";
        if (std::abs (before.swing - after.swing) > 1.0e-9)
            return "Swing " + number (after.swing * 100.0) + "%";
        if (before.timeSigNumerator != after.timeSigNumerator || before.timeSigDenominator != after.timeSigDenominator)
            return "Time signature " + std::to_string (after.timeSigNumerator) + "/" + std::to_string (after.timeSigDenominator);
        if (before.tempoPoints != after.tempoPoints)
            return "Tempo changes";

        if (before.arrangementName != after.arrangementName || before.arrangementIndex != after.arrangementIndex
            || before.otherArrangements != after.otherArrangements)
            return "Arrangements";

        {
            const auto c = compare (before.instruments, after.instruments);
            if (c.added != nullptr)   return "Add channel " + quoted (c.added->name, "");
            if (c.removed != nullptr) return "Delete channel " + quoted (c.removed->name, "");
            if (c.changedAfter != nullptr)
                return (c.changedBefore->name != c.changedAfter->name ? "Rename channel " : "Channel ") + quoted (c.changedAfter->name, "");
            if (c.reordered)          return "Channel order";
        }
        {
            const auto c = compare (before.patterns, after.patterns);
            if (c.added != nullptr)   return "Add pattern " + quoted (c.added->name, "");
            if (c.removed != nullptr) return "Delete pattern " + quoted (c.removed->name, "");
            if (c.changedAfter != nullptr) return describePattern (*c.changedBefore, *c.changedAfter);
            if (c.reordered)          return "Pattern order";
        }
        if (before.tracks != after.tracks)
            return describeTracks (before.tracks, after.tracks);
        if (before.mixer != after.mixer)
            return describeMixer (before.mixer, after.mixer);
        if (before.routingView != after.routingView)
            return "Arrange routing layout";
        if (before.automation != after.automation || before.automationClips != after.automationClips)
            return "Automation";
        if (before.chords != after.chords || before.chordParts != after.chordParts || before.chordLaneShown != after.chordLaneShown)
            return "Chords";
        if (before.markers != after.markers)
            return "Markers";
        if (before.loopEnabled != after.loopEnabled || before.loopStartBeat != after.loopStartBeat   // NOLINT: exact compare
            || before.loopEndBeat != after.loopEndBeat)                                              // NOLINT
            return "Loop range";
        if (! (before.info == after.info))
            return "Song info";
        if (before.looper != after.looper)
            return "Looper";
        if (before.video != after.video)
            return "Video";
        if (before.launchSync != after.launchSync || before.keepPerformance != after.keepPerformance)
            return "Clip launcher";
        if (before.peekNextId() != after.peekNextId())
            return "Edit";
        return "No change";
    }
}
