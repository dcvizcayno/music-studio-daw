#include "ms/model/Recording.h"
#include "ms/model/Arrangements.h"
#include "ms/model/Patterns.h"
#include "ms/model/Controls.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::model
{
    namespace
    {
        constexpr double minNoteBeats = 1.0 / 16.0;   // a 64th note
    }

    double countInBeats (CountIn c, double beatsPerBar) noexcept
    {
        switch (c)
        {
            case CountIn::oneBeat:  return 1.0;
            case CountIn::twoBeats: return 2.0;
            case CountIn::oneBar:   return beatsPerBar;
            case CountIn::twoBars:  return 2.0 * beatsPerBar;
            case CountIn::fourBars: return 4.0 * beatsPerBar;
            case CountIn::off:      break;
        }
        return 0.0;
    }

    const char* countInName (CountIn c) noexcept
    {
        switch (c)
        {
            case CountIn::oneBeat:  return "1 beat";
            case CountIn::twoBeats: return "2 beats";
            case CountIn::oneBar:   return "1 bar";
            case CountIn::twoBars:  return "2 bars";
            case CountIn::fourBars: return "4 bars";
            case CountIn::off:      break;
        }
        return "off";
    }

    CountIn countInFromName (const std::string& name) noexcept
    {
        for (const auto c : { CountIn::oneBeat, CountIn::twoBeats, CountIn::oneBar, CountIn::twoBars, CountIn::fourBars })
            if (name == countInName (c))
                return c;
        return CountIn::off;
    }

    AudioPlacement placeRecordedAudio (const Project& song, double startBeat, double latencySeconds)
    {
        if (latencySeconds >= 0.0)
            return { startBeat, latencySeconds };
        return { startBeat + song.beatsForSeconds (startBeat, -latencySeconds), 0.0 };
    }

    std::vector<RecordedNote> pairNotes (const std::vector<MidiEventAt>& events, double endBeat, double loopEnd)
    {
        std::vector<RecordedNote> out;
        struct Open { bool on = false; double beat = 0.0; float velocity = 0.0f; };
        std::array<std::array<Open, 128>, 16> open {};   // per channel and key

        auto close = [&] (Open& o, int key, double offBeat)
        {
            if (! o.on)
                return;
            auto end = offBeat;
            if (end < o.beat)   // the loop wrapped while the key was down
                end = loopEnd > o.beat ? loopEnd : o.beat + minNoteBeats;
            out.push_back ({ o.beat, std::max (minNoteBeats, end - o.beat), key, o.velocity });
            o.on = false;
        };

        for (const auto& e : events)
        {
            const auto type = e.status & 0xf0;
            const auto channel = e.status & 0x0f;
            const int key = e.data1 & 0x7f;
            auto& o = open[static_cast<size_t> (channel)][static_cast<size_t> (key)];
            if (type == 0x90 && e.data2 > 0)
            {
                close (o, key, e.beat);   // a repeated note-on ends the previous one
                o = { true, std::max (0.0, e.beat), std::clamp (e.data2 / 127.0f, 0.0f, 1.0f) };
            }
            else if (type == 0x80 || (type == 0x90 && e.data2 == 0))
            {
                close (o, key, e.beat);
            }
        }

        for (auto& channel : open)
            for (int key = 0; key < 128; ++key)
                close (channel[static_cast<size_t> (key)], key, std::max (endBeat, channel[static_cast<size_t> (key)].beat));

        std::stable_sort (out.begin(), out.end(), [] (const auto& a, const auto& b) { return a.startBeat < b.startBeat; });
        return out;
    }

    TakeResult addRecordedTake (Project& song, Id trackId, Id instrumentId, const std::vector<RecordedNote>& notes,
                                double fromBeat, double toBeat, const std::string& name, int maxBars)
    {
        return addRecordedTake (song, trackId, std::map<Id, std::vector<RecordedNote>> { { instrumentId, notes } },
                                fromBeat, toBeat, name, maxBars);
    }

    TakeResult addRecordedTake (Project& song, Id trackId, const std::map<Id, std::vector<RecordedNote>>& notesByInstrument,
                                double fromBeat, double toBeat, const std::string& name, int maxBars)
    {
        TakeResult result;
        if (song.findTrack (trackId) == nullptr)
            return result;

        bool any = false;
        auto lastEnd = toBeat;
        auto firstStart = fromBeat;
        for (const auto& [instrumentId, notes] : notesByInstrument)
        {
            if (song.findInstrument (instrumentId) == nullptr)
                continue;
            for (const auto& n : notes)
            {
                any = true;
                lastEnd = std::max (lastEnd, n.startBeat + n.lengthBeats);
                firstStart = std::min (firstStart, n.startBeat);
            }
        }
        if (! any)
            return result;

        const auto bar = std::max (0.25, song.beatsPerBar());
        const auto start = std::floor (std::max (0.0, firstStart) / bar + 1.0e-9) * bar;
        const auto end = std::max (start + bar, std::ceil (lastEnd / bar - 1.0e-9) * bar);
        const auto stepsPerBar = std::max (1, static_cast<int> (std::lround (bar / beatsPerStep)));
        const auto longest = std::max (1, maxPatternSteps / stepsPerBar);   // bars a pattern can hold
        const auto chunkBars = maxBars > 0 ? std::min (maxBars, longest) : longest;

        int part = 1;
        for (auto chunk = start; chunk < end - 1.0e-9; chunk += chunkBars * bar)
        {
            const auto chunkEnd = std::min (end, chunk + chunkBars * bar);
            auto starts = [&] (const RecordedNote& n) { return n.startBeat >= chunk - 1.0e-9 && n.startBeat < chunkEnd - 1.0e-9; };
            bool hasNotes = false;
            for (const auto& [instrumentId, notes] : notesByInstrument)
                if (song.findInstrument (instrumentId) != nullptr)
                    hasNotes = hasNotes || std::any_of (notes.begin(), notes.end(), starts);
            if (! hasNotes)
                continue;   // silent stretches get no pattern

            const auto patternId = song.addPattern (part == 1 ? name : name + " " + std::to_string (part));
            ++part;
            auto* pattern = song.findPattern (patternId);
            const auto bars = static_cast<int> (std::lround ((chunkEnd - chunk) / bar));
            pattern->lengthSteps = std::max (1, bars) * stepsPerBar;
            for (const auto& [instrumentId, notes] : notesByInstrument)
            {
                if (song.findInstrument (instrumentId) == nullptr)
                    continue;
                for (const auto& n : notes)
                {
                    if (! starts (n))
                        continue;
                    Note note;
                    note.id = song.newId();
                    note.startBeat = std::max (0.0, n.startBeat - chunk);
                    note.lengthBeats = std::clamp (n.lengthBeats, minNoteBeats, std::max (minNoteBeats, chunkEnd - n.startBeat));
                    note.key = std::clamp (n.key, 0, 127);
                    note.velocity = std::clamp (n.velocity, 0.01f, 1.0f);
                    note.pan = n.pan; note.finePitch = n.finePitch; note.modX = n.modX; note.modY = n.modY;
                    pattern->notes[instrumentId].push_back (note);
                    ++result.notes;
                }
            }
            result.patterns.push_back (patternId);
            result.clips.push_back (song.addPatternClip (trackId, patternId, chunk));
        }
        song.changed();
        return result;
    }

    int quantizeNotes (Project& song, Id patternId, Id instrumentId, double gridBeats, float strength,
                       const std::vector<Id>& only, bool lengths)
    {
        auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr || gridBeats <= 0.0)
            return 0;
        const auto it = pattern->notes.find (instrumentId);
        if (it == pattern->notes.end())
            return 0;

        strength = std::clamp (strength, 0.0f, 1.0f);
        const auto patternLength = pattern->lengthBeats();
        int moved = 0;
        for (auto& note : it->second)
        {
            if (! only.empty() && std::find (only.begin(), only.end(), note.id) == only.end())
                continue;
            const auto oldStart = note.startBeat, oldLength = note.lengthBeats;
            const auto end = note.startBeat + note.lengthBeats;   // with `lengths` the end snaps too, else the length is kept
            const auto target = std::round (note.startBeat / gridBeats) * gridBeats;
            note.startBeat = std::clamp (note.startBeat + (target - note.startBeat) * strength, 0.0,
                                         std::max (0.0, patternLength - minNoteBeats));
            if (lengths)
            {
                const auto endTarget = std::max (target + gridBeats, std::round (end / gridBeats) * gridBeats);
                const auto newEnd = end + (endTarget - end) * strength;
                note.lengthBeats = std::max (minNoteBeats, newEnd - note.startBeat);
            }
            if (std::abs (note.startBeat - oldStart) > 1.0e-9 || std::abs (note.lengthBeats - oldLength) > 1.0e-9)
                ++moved;
        }
        if (moved > 0)
            song.changed();
        return moved;
    }

    std::vector<RecordedNote> notesInRange (const std::vector<RecordedNote>& notes, double from, double to)
    {
        std::vector<RecordedNote> kept;
        if (to <= from)
            return kept;
        for (auto n : notes)
        {
            if (n.startBeat < from - 1.0e-9 || n.startBeat >= to)
                continue;
            n.lengthBeats = std::max (minNoteBeats, std::min (n.lengthBeats, to - n.startBeat));
            kept.push_back (n);
        }
        return kept;
    }

    int clearAudioRange (Project& song, Id trackId, double from, double to)
    {
        auto* track = song.findTrack (trackId);
        if (track == nullptr || to <= from)
            return 0;

        std::vector<Id> crossing;
        for (const auto& c : track->clips)
            if (c.kind == ClipKind::audio && c.startBeat < to && c.endBeat() > from)
                crossing.push_back (c.id);
        if (crossing.empty())
            return 0;

        // Cut at both edges (splitClip ignores cuts too close to a clip's ends), then
        // drop every audio piece that lies inside the range.
        for (const auto id : crossing)
        {
            const auto right = song.splitClip (id, from);
            song.splitClip (right != invalidId ? right : id, to);
        }
        track = song.findTrack (trackId);
        std::vector<Id> inside;
        constexpr double slack = 1.0 / 64.0;
        for (const auto& c : track->clips)
            if (c.kind == ClipKind::audio && c.startBeat >= from - slack && c.endBeat() <= to + slack)
                inside.push_back (c.id);
        for (const auto id : inside)
            song.removeClip (id);
        return static_cast<int> (std::max (inside.size(), crossing.size()));
    }

    std::vector<PassSlice> slicePasses (double fileStartBeat, double fileBeats, double rangeFrom, double rangeTo,
                                        bool looping, double bpm, double minBeats)
    {
        std::vector<PassSlice> out;
        const auto length = rangeTo - rangeFrom;
        if (length <= 0.0 || fileBeats <= 0.0 || bpm <= 0.0)
            return out;
        const auto bps = bpm / 60.0;
        const auto rawEnd = fileStartBeat + fileBeats;
        auto add = [&] (int pass, double rawFrom, double rawTo, double songFrom)
        {
            if (rawTo - rawFrom < std::min (minBeats, length) - 1.0e-9)
                return;
            out.push_back ({ pass, songFrom, songFrom + (rawTo - rawFrom), (rawFrom - fileStartBeat) / bps });
        };

        // Pass 0: in place, from where the file starts (or the range start) to the range end.
        const auto first = std::max (fileStartBeat, rangeFrom);
        if (first < rangeTo)
            add (0, first, std::min (rawEnd, rangeTo), first);
        if (! looping || fileStartBeat >= rangeTo)
            return out;

        // Later passes: transport time past the range end maps back onto the range.
        for (int pass = 1; pass < 10000; ++pass)
        {
            const auto rawFrom = rangeTo + (pass - 1) * length;
            if (rawFrom >= rawEnd)
                break;
            add (pass, rawFrom, std::min (rawEnd, rawFrom + length), rangeFrom);
        }
        return out;
    }

    namespace
    {
        // Events stamped past the range end belong to the next pass; one moved before the
        // range start (by latency) to the previous.
        std::map<int, std::vector<MidiEventAt>> splitPasses (std::vector<MidiEventAt> events, double rangeFrom, double rangeTo)
        {
            std::map<int, std::vector<MidiEventAt>> byPass;
            const auto length = rangeTo - rangeFrom;
            if (length <= 0.0)
                return byPass;
            for (auto e : events)
            {
                auto pass = static_cast<int> (e.pass);
                while (e.beat >= rangeTo)   { e.beat -= length; ++pass; }
                if (pass > 0 && e.beat < rangeFrom) { e.beat += length; --pass; }
                byPass[pass].push_back (e);
            }
            return byPass;
        }
    }

    std::map<int, std::vector<RecordedNote>> notesByPass (std::vector<MidiEventAt> events, double rangeFrom,
                                                          double rangeTo, double endBeat, int lastPass)
    {
        std::map<int, std::vector<RecordedNote>> out;
        const auto length = rangeTo - rangeFrom;
        if (length <= 0.0)
            return out;

        const auto byPass = splitPasses (std::move (events), rangeFrom, rangeTo);
        for (const auto& [pass, list] : byPass)
        {
            auto notes = notesInRange (pairNotes (list, pass >= lastPass ? std::min (endBeat, rangeTo) : rangeTo, rangeTo),
                                       rangeFrom, rangeTo);
            if (! notes.empty())
                out[pass] = std::move (notes);
        }
        return out;
    }

    std::vector<RecordedControl> controlsFrom (const std::vector<MidiEventAt>& events)
    {
        std::vector<RecordedControl> out;
        for (const auto& e : events)
        {
            RecordedControl c;
            if (midiToControl (e.status, e.data1, e.data2, c.lane, c.value))
            {
                c.beat = e.beat;
                out.push_back (c);
            }
        }
        return out;
    }

    std::map<int, std::vector<RecordedControl>> controlsByPass (std::vector<MidiEventAt> events, double rangeFrom, double rangeTo)
    {
        std::map<int, std::vector<RecordedControl>> out;
        for (const auto& [pass, list] : splitPasses (std::move (events), rangeFrom, rangeTo))
        {
            auto controls = controlsFrom (list);
            controls.erase (std::remove_if (controls.begin(), controls.end(),
                                            [rangeFrom, rangeTo] (const auto& c) { return c.beat < rangeFrom || c.beat >= rangeTo; }),
                            controls.end());
            if (! controls.empty())
                out[pass] = std::move (controls);
        }
        return out;
    }

    int addRecordedControls (Project& song, const TakeResult& take, Id instrumentId, const std::vector<RecordedControl>& controls)
    {
        if (controls.empty() || song.findInstrument (instrumentId) == nullptr)
            return 0;

        auto sorted = controls;
        std::stable_sort (sorted.begin(), sorted.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });

        int written = 0;
        for (const auto clipId : take.clips)
        {
            const auto* clip = song.findClip (clipId);
            if (clip == nullptr || clip->kind != ClipKind::pattern)
                continue;
            auto* pattern = song.findPattern (clip->patternId);
            if (pattern == nullptr)
                continue;
            const auto from = clip->startBeat, to = clip->endBeat();

            std::map<int, std::vector<ControlPoint>> lanes;
            std::map<int, float> before;   // the value each lane had when the clip starts
            for (const auto& c : sorted)
            {
                if (c.lane < 0 || c.lane > lastControlLane)
                    continue;
                if (c.beat < from)
                    before[c.lane] = c.value;
                else if (c.beat < to)
                    lanes[c.lane].push_back ({ c.beat - from, std::clamp (c.value, 0.0f, 1.0f) });
            }
            for (const auto& [lane, value] : before)
                if (lanes.count (lane) != 0 && (lanes[lane].empty() || lanes[lane].front().beat > 1.0e-9))
                    lanes[lane].insert (lanes[lane].begin(), ControlPoint { 0.0, value });

            for (auto& [lane, points] : lanes)
            {
                simplifyControls (points);
                auto& target = pattern->controls[instrumentId][lane];
                replaceControlRange (target, 0.0, clip->lengthBeats, points);
                written += static_cast<int> (points.size());
            }
        }
        if (written > 0)
            song.changed();
        return written;
    }

    // ---- FL-style recording (ADR-0072) ----------------------------------------------------

    void quantizeRecorded (std::vector<RecordedNote>& notes, double gridBeats) noexcept
    {
        if (! (gridBeats > 0.0))
            return;
        for (auto& n : notes)
            n.startBeat = std::max (0.0, std::round (n.startBeat / gridBeats) * gridBeats);
        std::stable_sort (notes.begin(), notes.end(), [] (const auto& a, const auto& b) { return a.startBeat < b.startBeat; });
    }

    int recordIntoPattern (Project& song, Id patternId, Id instrumentId, std::vector<RecordedNote> notes)
    {
        auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr || song.findInstrument (instrumentId) == nullptr || notes.empty())
            return 0;
        const auto length = pattern->lengthBeats();
        if (length <= 0.0)
            return 0;
        auto& list = pattern->notes[instrumentId];
        int added = 0;
        for (auto n : notes)
        {
            auto start = std::fmod (std::max (0.0, n.startBeat), length);
            if (length - start < minNoteBeats * 0.5)   // a hair before the loop end belongs to its start
                start = 0.0;
            Note note;
            note.id = song.newId();
            note.startBeat = start;
            note.lengthBeats = std::clamp (n.lengthBeats, minNoteBeats, std::max (minNoteBeats, length - start));
            note.key = std::clamp (n.key, 0, 127);
            note.velocity = std::clamp (n.velocity, 0.0f, 1.0f);
            note.pan = n.pan; note.finePitch = n.finePitch; note.modX = n.modX; note.modY = n.modY;
            list.push_back (note);
            ++added;
        }
        std::stable_sort (list.begin(), list.end(), [] (const Note& a, const Note& b) { return a.startBeat < b.startBeat; });
        song.changed();
        return added;
    }

    int clearEmptyClips (Project& song, Id trackId, double from, double to)
    {
        const auto empty = [] (const auto& lists)
        {
            return std::all_of (lists.begin(), lists.end(), [] (const auto& l) { return l.second.empty(); });
        };
        std::vector<std::pair<Id, Id>> found;   // clip, pattern
        if (const auto* t = song.findTrack (trackId))
            for (const auto& c : t->clips)
                if (c.kind == ClipKind::pattern && c.takeGroup == invalidId && c.startBeat < to && c.endBeat() > from)
                    if (const auto* p = song.findPattern (c.patternId);
                        p != nullptr && empty (p->notes) && empty (p->controls)
                        && std::all_of (p->steps.begin(), p->steps.end(), [] (const auto& s)
                                        { return std::all_of (s.second.begin(), s.second.end(), [] (auto v) { return v == 0; }); }))
                        found.emplace_back (c.id, c.patternId);
        for (const auto& [clip, pattern] : found)
        {
            if (arrangements::patternUses (song, pattern) == 1 && song.patterns.size() > 1
                && patterns::deletePattern (song, pattern, 1).empty())
                continue;
            auto& clips = song.findTrack (trackId)->clips;
            clips.erase (std::remove_if (clips.begin(), clips.end(), [id = clip] (const auto& c) { return c.id == id; }), clips.end());
        }
        if (! found.empty())
            song.changed();
        return static_cast<int> (found.size());
    }

    std::map<Id, std::vector<RecordedNote>> scoreLogNotes (const std::vector<ScoreEvent>& log, double fromSeconds,
                                                           double toSeconds, double bpm)
    {
        std::map<Id, std::vector<RecordedNote>> out;
        if (! (bpm > 0.0) || toSeconds <= fromSeconds)
            return out;
        double first = toSeconds;
        bool any = false;
        for (const auto& e : log)
            if (e.seconds >= fromSeconds && e.seconds <= toSeconds && (e.status & 0xf0) == 0x90 && e.data2 > 0)
            {
                first = std::min (first, e.seconds);
                any = true;
            }
        if (! any)
            return out;

        const auto beatsPerSecond = bpm / 60.0;
        std::map<Id, std::vector<MidiEventAt>> byInstrument;
        for (const auto& e : log)
            if (e.seconds >= first && e.seconds <= toSeconds && e.instrument != invalidId)
                byInstrument[e.instrument].push_back ({ (e.seconds - first) * beatsPerSecond, e.status, e.data1, e.data2, 0 });
        const auto endBeat = (toSeconds - first) * beatsPerSecond;
        for (const auto& [instrument, events] : byInstrument)
            if (auto notes = pairNotes (events, endBeat); ! notes.empty())
                out[instrument] = std::move (notes);
        return out;
    }

    int dumpScoreLog (Project& song, Id patternId, const std::map<Id, std::vector<RecordedNote>>& notes)
    {
        auto* pattern = song.findPattern (patternId);
        if (pattern == nullptr)
            return 0;
        const auto maxBeats = maxPatternSteps * beatsPerStep;
        double end = 0.0;
        for (const auto& [instrument, list] : notes)
            if (song.findInstrument (instrument) != nullptr)
                for (const auto& n : list)
                    if (n.startBeat < maxBeats)
                        end = std::max (end, std::min (maxBeats, n.startBeat + n.lengthBeats));
        if (end <= 0.0)
            return 0;

        const auto bar = song.beatsPerBar();
        const auto wantBeats = std::min (maxBeats, std::ceil (end / bar - 1.0e-9) * bar);
        pattern->lengthSteps = std::max (pattern->lengthSteps, static_cast<int> (std::lround (wantBeats / beatsPerStep)));

        int added = 0;
        for (const auto& [instrument, list] : notes)
        {
            if (song.findInstrument (instrument) == nullptr)
                continue;
            auto& into = pattern->notes[instrument];
            for (const auto& n : list)
            {
                if (n.startBeat >= maxBeats)
                    continue;
                Note note;
                note.id = song.newId();
                note.startBeat = n.startBeat;
                note.lengthBeats = std::clamp (n.lengthBeats, minNoteBeats, maxBeats - n.startBeat);
                note.key = std::clamp (n.key, 0, 127);
                note.velocity = std::clamp (n.velocity, 0.0f, 1.0f);
                note.pan = n.pan; note.finePitch = n.finePitch; note.modX = n.modX; note.modY = n.modY;
            note.pan = n.pan; note.finePitch = n.finePitch; note.modX = n.modX; note.modY = n.modY;
                into.push_back (note);
                ++added;
            }
            std::stable_sort (into.begin(), into.end(), [] (const Note& a, const Note& b) { return a.startBeat < b.startBeat; });
        }
        if (added > 0)
            song.changed();
        return added;
    }

    void applyNoteDetails (std::vector<RecordedNote>& notes, const std::vector<NoteDetail>& details)
    {
        std::vector<size_t> order (notes.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::stable_sort (order.begin(), order.end(), [&notes] (size_t a, size_t b) { return notes[a].startBeat < notes[b].startBeat; });
        std::map<int, size_t> used;
        for (const auto i : order)
        {
            auto& n = notes[i];
            auto& next = used[n.key];
            size_t seen = 0;
            for (const auto& d : details)
            {
                if (d.key != n.key)
                    continue;
                if (seen++ < next)
                    continue;
                if (d.velocity >= 0.0f)
                    n.velocity = std::clamp (d.velocity, 0.0f, 1.0f);
                n.pan = std::clamp (d.pan, 0.0f, 1.0f);
                n.finePitch = std::clamp (d.finePitch, 0.0f, 1.0f);
                n.modX = std::clamp (d.modX, 0.0f, 1.0f);
                n.modY = std::clamp (d.modY, 0.0f, 1.0f);
                break;
            }
            ++next;
        }
    }
}
