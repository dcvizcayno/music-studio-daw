#include <ms/model/MidiMerge.h>

#include <ms/model/Arrangements.h>
#include <ms/model/Controls.h>
#include <ms/model/GeneralMidi.h>
#include <ms/model/Groove.h>
#include <ms/model/Routing.h>
#include <ms/model/TrackGroups.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>

namespace ms::model
{
    namespace
    {
        constexpr double eps = 1.0e-9;
        constexpr double minPlayableDuration = 0.01;
        constexpr double maxPatternBeats = static_cast<double> (maxPatternSteps) * beatsPerStep;   // 1024.0 beats
        constexpr int maxRepeatIterations = 4096;

        bool isDrumInstrument (const Project& song, Id instId) noexcept
        {
            const auto* inst = song.findInstrument (instId);
            if (inst == nullptr)
                return false;
            return isDrum (inst->kind)
                || (inst->kind == InstrumentKind::soundfont && inst->bank == gm::drumBank);
        }

        bool isBankOrProgramLane (int lane) noexcept
        {
            return lane == programLane || lane == 0 || lane == 32;
        }

        std::string laneDisplayName (int lane)
        {
            if (lane == pitchBendLane) return "Pitch bend";
            if (lane == programLane) return "Program change";
            if (lane == 64) return "Sustain (CC 64)";
            if (lane == 1) return "Mod wheel (CC 1)";
            if (lane == 7) return "Volume (CC 7)";
            if (lane == 10) return "Pan (CC 10)";
            if (lane == 11) return "Expression (CC 11)";
            return "CC " + std::to_string (lane);
        }

        int stepsNeededForLength (double beats) noexcept
        {
            if (beats <= eps)
                return 1;
            const auto raw = static_cast<int> (std::ceil (beats / beatsPerStep - 1.0e-7));
            return std::clamp (std::max (1, raw), 1, maxPatternSteps);
        }

        void addExclusion (std::vector<ExclusionCount>& list, const std::string& reason, int count)
        {
            if (count <= 0)
                return;
            for (auto& e : list)
            {
                if (e.reason == reason)
                {
                    e.count += count;
                    return;
                }
            }
            list.push_back ({ reason, count });
        }

        const Clip* findClipAndTrack (const Project& song, Id clipId, const Track** outTrack = nullptr)
        {
            for (const auto& t : song.tracks)
                for (const auto& c : t.clips)
                    if (c.id == clipId)
                    {
                        if (outTrack != nullptr)
                            *outTrack = &t;
                        return &c;
                    }
            return nullptr;
        }

        void appendUnique (std::vector<std::string>& list, const std::string& text)
        {
            if (std::find (list.begin(), list.end(), text) == list.end())
                list.push_back (text);
        }
    }

    int countPatternReferences (const Project& song, Id patternId) noexcept
    {
        if (patternId == invalidId)
            return 0;
        int count = 0;
        for (const auto& t : song.tracks)
            for (const auto& c : t.clips)
                if (c.kind == ClipKind::pattern && c.patternId == patternId)
                    ++count;
        for (const auto& arr : song.otherArrangements)
        {
            for (const auto& t : arr.tracks)
                for (const auto& c : t.clips)
                    if (c.kind == ClipKind::pattern && c.patternId == patternId)
                        ++count;
        }
        return count;
    }

    Id clonePatternForClip (Project& song, Id clipId)
    {
        Track* ownerTrack = nullptr;
        auto* clip = song.findClip (clipId, &ownerTrack);
        if (clip == nullptr || clip->kind != ClipKind::pattern)
            return invalidId;
        const auto* src = song.findPattern (clip->patternId);
        if (src == nullptr)
            return invalidId;

        Pattern copy = *src;
        copy.id = song.newId();
        copy.name = src->name + " (Copy)";
        for (auto& [instId, notes] : copy.notes)
            for (auto& n : notes)
                n.id = song.newId();

        const auto newPatternId = copy.id;
        song.patterns.push_back (std::move (copy));

        // Re-locate clip after potential reallocation (tracks vector untouched, but safe).
        if (auto* targetClip = song.findClip (clipId))
            targetClip->patternId = newPatternId;
        return newPatternId;
    }

    bool isMidiClipTrackEligible (const Project& song, const Track* track) noexcept
    {
        if (track == nullptr || ! track->holdsClips())
            return false;
        if (track->frozen || song.playsFrozen (*track))
            return false;
        return std::none_of (track->clips.begin(), track->clips.end(),
                             [] (const Clip& c) { return c.kind == ClipKind::audio; });
    }

    ScheduledClipEvents projectClipEvents (const Project& song, const Track& track, const Clip& clip,
                                           int sourceIndex, double originBeat, bool forceStepsToNotes)
    {
        ScheduledClipEvents out;
        out.clipId = clip.id;
        out.trackId = track.id;
        out.patternId = clip.patternId;
        out.startBeat = clip.startBeat;
        out.endBeat = clip.endBeat();
        out.sourceIndex = sourceIndex;

        const auto* pattern = song.findPattern (clip.patternId);
        if (pattern == nullptr)
            return out;

        out.sourceLabel = pattern->name.empty() ? track.name : (track.name + " / " + pattern->name);
        const double patternLen = pattern->lengthBeats();
        const double clipStart = clip.startBeat;
        const double clipEnd = clip.endBeat();
        if (! std::isfinite (patternLen) || patternLen <= eps
            || ! std::isfinite (clipStart) || ! std::isfinite (clipEnd) || clipEnd <= clipStart + eps)
            return out;

        const double offset = std::fmod (std::max (0.0, clip.patternOffsetBeats), patternLen);
        int iterations = 0;

        // Track whether step positions align cleanly to the merged grid with preserved odd/even swing parity.
        const double firstRepeat = clipStart - offset;
        const double relStepsF = (firstRepeat - originBeat) / beatsPerStep;
        const auto relStepsI = static_cast<long long> (std::llround (relStepsF));
        const bool gridAligned = ! forceStepsToNotes
                              && std::abs (relStepsF - static_cast<double> (relStepsI)) < 1.0e-6
                              && ((relStepsI % 2) == 0)
                              && std::abs (offset) < 1.0e-6
                              && std::abs ((clipStart - originBeat) / beatsPerStep - std::round ((clipStart - originBeat) / beatsPerStep)) < 1.0e-6;

        for (double repeat = firstRepeat; repeat < clipEnd - eps && iterations < maxRepeatIterations; repeat += patternLen, ++iterations)
        {
            // 1. Notes (exact ProjectPlayer.cpp:1909-1984 semantics)
            for (const auto& [instId, notes] : pattern->notes)
            {
                if (song.findInstrument (instId) == nullptr)
                    continue;
                for (const auto& n : notes)
                {
                    if (n.startBeat >= patternLen - eps)
                        continue;
                    if (n.muted)
                    {
                        const double on = repeat + n.startBeat;
                        if (on >= clipStart - eps && on < clipEnd - eps)
                            ++out.excludedMutedNotes;
                        continue;
                    }
                    const double on = repeat + n.startBeat;
                    if (on < clipStart - eps || on >= clipEnd - eps)
                        continue;
                    const double off = std::min ({ on + std::max (minPlayableDuration, n.lengthBeats),
                                                   clipEnd,
                                                   repeat + patternLen });
                    if (off <= on + eps)
                        continue;

                    PlannedNote pn;
                    pn.startBeat = on;
                    pn.lengthBeats = off - on;
                    pn.key = n.key;
                    pn.velocity = n.velocity;
                    pn.release = n.release;
                    pn.pan = n.pan;
                    pn.finePitch = n.finePitch;
                    pn.modX = n.modX;
                    pn.modY = n.modY;
                    pn.group = n.group;
                    pn.slide = n.slide;
                    pn.porta = n.porta;
                    pn.articulations = n.articulations;
                    pn.spelling = n.spelling;
                    pn.articulation = n.articulation;
                    pn.articulationAddOns = n.articulationAddOns;
                    pn.sourceIndex = sourceIndex;
                    out.notesByInstrument[instId].push_back (std::move (pn));
                }
            }

            // 2. Rack steps (exact ProjectPlayer.cpp:1862-1886 semantics)
            for (const auto& [instId, lane] : pattern->steps)
            {
                const auto* inst = song.findInstrument (instId);
                if (inst == nullptr)
                    continue;
                const bool hasSwing = std::abs (song.swing) > 1.0e-6f && std::abs (inst->swingMix) > 1.0e-6f;
                const bool convertSteps = forceStepsToNotes || ! gridAligned || hasSwing;

                for (size_t s = 0; s < lane.size(); ++s)
                {
                    if (lane[s] == 0)
                        continue;
                    const double grid = repeat + static_cast<double> (s) * beatsPerStep;
                    if (grid < clipStart - eps || grid >= clipEnd - eps)
                        continue;
                    const double delay = groove::stepDelayBeats (static_cast<int> (s), song.swing, inst->swingMix);
                    const double on = grid + delay;
                    if (on >= clipEnd - eps)
                        continue;
                    const double off = std::min (grid + beatsPerStep, clipEnd);
                    if (off <= on + eps)
                        continue;

                    if (! convertSteps)
                    {
                        const auto targetStep = static_cast<int> (std::llround ((grid - originBeat) / beatsPerStep));
                        if (targetStep >= 0 && targetStep < maxPatternSteps)
                        {
                            out.preservedStepsByInstrument[instId].push_back ({ targetStep, lane[s] });
                            continue;
                        }
                    }

                    // Materialize as accurately positioned note with source swing applied once.
                    PlannedNote pn;
                    pn.startBeat = on;
                    pn.lengthBeats = std::max (minPlayableDuration, off - on);
                    pn.key = 60;
                    pn.velocity = std::clamp (static_cast<float> (lane[s]) / 127.0f, 0.01f, 1.0f);
                    pn.release = 0.5f;
                    pn.sourceIndex = sourceIndex;
                    pn.fromStep = true;
                    out.notesByInstrument[instId].push_back (std::move (pn));
                    ++out.convertedStepCount;
                }
            }

            // 3. Control lanes (exact ProjectPlayer.cpp:1986-2013 semantics)
            for (const auto& [instId, lanes] : pattern->controls)
            {
                const auto* inst = song.findInstrument (instId);
                if (inst == nullptr)
                    continue;
                for (const auto& [lane, points] : lanes)
                {
                    if (points.empty())
                        continue;
                    if (lane == programLane && ! inst->followProgramChanges)
                        continue;

                    auto& dest = out.controlsByInstrument[instId][lane];
                    // Mid-pattern clip start: carry effective initial control value at clipStart once.
                    if (repeat < clipStart - eps && repeat + patternLen > clipStart + eps)
                    {
                        const float carried = controlValueAt (points, clipStart - repeat, controllerDefault (lane));
                        dest.push_back ({ lane, clipStart, carried, sourceIndex });
                    }
                    for (const auto& pt : points)
                    {
                        if (pt.beat >= patternLen - eps)
                            break;
                        const double at = repeat + pt.beat;
                        if (at < clipStart - eps || at >= clipEnd - eps)
                            continue;
                        dest.push_back ({ lane, at, pt.value, sourceIndex });
                    }
                }
            }
        }

        return out;
    }

    void analyzeTargetConflicts (Id targetInstrument,
                                 const std::vector<PlannedNote>& notes,
                                 const std::map<int, std::vector<PlannedControl>>& controlsByLane,
                                 std::vector<LaneConflict>& outConflicts,
                                 std::vector<KeyOverlapWarning>& outOverlaps)
    {
        // 1. Same-key overlapping notes from different sources (retrigger risk).
        std::vector<const PlannedNote*> sortedNotes;
        sortedNotes.reserve (notes.size());
        for (const auto& n : notes)
            sortedNotes.push_back (&n);
        std::stable_sort (sortedNotes.begin(), sortedNotes.end(),
                          [] (const PlannedNote* a, const PlannedNote* b) { return a->startBeat < b->startBeat; });

        std::set<std::pair<int, long long>> reportedOverlap;
        for (size_t i = 0; i < sortedNotes.size(); ++i)
        {
            const auto* a = sortedNotes[i];
            const double aEnd = a->startBeat + a->lengthBeats;
            for (size_t j = i + 1; j < sortedNotes.size(); ++j)
            {
                const auto* b = sortedNotes[j];
                if (b->startBeat >= aEnd - 1.0e-6)
                    break;
                if (b->key == a->key && b->sourceIndex != a->sourceIndex)
                {
                    const auto bucket = static_cast<long long> (std::llround (b->startBeat * 480.0));
                    if (reportedOverlap.emplace (a->key, bucket).second)
                    {
                        KeyOverlapWarning w;
                        w.targetInstrument = targetInstrument;
                        w.key = a->key;
                        w.beat = b->startBeat;
                        w.sourceIndices = { std::min (a->sourceIndex, b->sourceIndex),
                                            std::max (a->sourceIndex, b->sourceIndex) };
                        outOverlaps.push_back (std::move (w));
                    }
                }
            }
        }

        // 2. Control lane conflicts (CC, sustain, pitch bend, program) when >= 2 distinct sources write disagreeing values.
        for (const auto& [lane, pts] : controlsByLane)
        {
            std::set<int> sources;
            double minBeat = std::numeric_limits<double>::infinity();
            double maxBeat = -std::numeric_limits<double>::infinity();
            for (const auto& p : pts)
            {
                sources.insert (p.sourceIndex);
                minBeat = std::min (minBeat, p.beat);
                maxBeat = std::max (maxBeat, p.beat);
            }
            if (sources.size() < 2)
                continue;

            // Check whether sources actually disagree at any event time.
            std::map<int, std::vector<ControlPoint>> bySource;
            for (const auto& p : pts)
                bySource[p.sourceIndex].push_back ({ p.beat, p.value });
            for (auto& [src, vec] : bySource)
                std::stable_sort (vec.begin(), vec.end(), [] (const auto& a, const auto& b) { return a.beat < b.beat; });

            bool disagrees = false;
            const float defVal = controllerDefault (lane);
            for (const auto& p : pts)
            {
                float firstVal = -1.0f;
                bool hasFirst = false;
                for (const auto& [src, vec] : bySource)
                {
                    const float v = controlValueAt (vec, p.beat, defVal);
                    if (! hasFirst)
                    {
                        firstVal = v;
                        hasFirst = true;
                    }
                    else if (std::abs (v - firstVal) > 1.0f / 256.0f)
                    {
                        disagrees = true;
                        break;
                    }
                }
                if (disagrees)
                    break;
            }
            if (disagrees)
            {
                LaneConflict c;
                c.targetInstrument = targetInstrument;
                c.lane = lane;
                c.sourceIndices.assign (sources.begin(), sources.end());
                c.startBeat = std::isfinite (minBeat) ? minBeat : 0.0;
                c.endBeat = std::isfinite (maxBeat) ? maxBeat : c.startBeat;
                c.description = laneDisplayName (lane) + " conflict across " + std::to_string (sources.size()) + " sources";
                outConflicts.push_back (std::move (c));
            }
        }
    }

    std::vector<ControlPoint> resolveControlLane (int lane,
                                                  const std::vector<PlannedControl>& points,
                                                  ConflictResolution policy,
                                                  int preferredSourceIndex)
    {
        if (points.empty() || policy == ConflictResolution::notesOnly)
            return {};

        std::set<int> sources;
        for (const auto& p : points)
            sources.insert (p.sourceIndex);

        int chosenSource = -1;
        if (sources.size() >= 2)
        {
            if (policy == ConflictResolution::keepFirst)
                chosenSource = *sources.begin();
            else if (policy == ConflictResolution::keepSourceIndex)
                chosenSource = sources.count (preferredSourceIndex) ? preferredSourceIndex : *sources.begin();
        }

        std::vector<ControlPoint> out;
        out.reserve (points.size());
        for (const auto& p : points)
        {
            if (chosenSource >= 0 && p.sourceIndex != chosenSource)
                continue;
            out.push_back ({ std::max (0.0, p.beat), std::clamp (p.value, 0.0f, 1.0f) });
        }
        std::stable_sort (out.begin(), out.end(), [] (const ControlPoint& a, const ControlPoint& b) { return a.beat < b.beat; });

        // Collapse duplicate timestamps keeping the latest event at identical beat.
        std::vector<ControlPoint> dedup;
        dedup.reserve (out.size());
        for (const auto& pt : out)
        {
            if (! dedup.empty() && std::abs (dedup.back().beat - pt.beat) < 1.0e-7)
                dedup.back().value = pt.value;
            else
                dedup.push_back (pt);
        }
        if (lane != programLane)
            simplifyControls (dedup);
        if (dedup.size() > maxControlPoints)
            dedup.resize (maxControlPoints);
        return dedup;
    }

    std::vector<PlannedPatternChunk> splitIntoPatternChunks (
        const std::map<Id, PlannedLaneData>& localLanes,
        double originBeat,
        double totalLengthBeats,
        const std::string& baseName,
        bool roundUpToWholeSteps)
    {
        std::vector<PlannedPatternChunk> chunks;
        const double totalLen = std::max (0.0, totalLengthBeats);
        if (totalLen <= maxPatternBeats + eps)
        {
            PlannedPatternChunk chunk;
            chunk.startBeat = originBeat;
            chunk.lengthBeats = totalLen;
            chunk.lengthSteps = roundUpToWholeSteps ? stepsNeededForLength (totalLen) : std::clamp (static_cast<int> (std::ceil (totalLen / beatsPerStep - 1.0e-7)), 1, maxPatternSteps);
            chunk.name = baseName;
            chunk.lanes = localLanes;
            chunks.push_back (std::move (chunk));
            return chunks;
        }

        // Multi-chunk split for oversized results (> 1024 beats).
        // Prefer cutting at a step boundary where no note is held (searching backward up to 64 beats from max edge).
        double cursor = 0.0;
        int partNumber = 1;
        while (cursor < totalLen - eps && partNumber <= 64)
        {
            const double hardEnd = std::min (totalLen, cursor + maxPatternBeats);
            double cut = hardEnd;
            if (hardEnd < totalLen - eps)
            {
                auto heldAt = [&] (double t) -> int
                {
                    int count = 0;
                    for (const auto& [instId, lane] : localLanes)
                        for (const auto& n : lane.notes)
                            if (n.startBeat < t - eps && n.startBeat + n.lengthBeats > t + eps)
                                ++count;
                    return count;
                };

                if (heldAt (cut) > 0)
                {
                    const double minSearch = std::max (cursor + 4.0, hardEnd - 64.0);
                    int bestHeld = heldAt (cut);
                    double bestCut = cut;
                    for (double candidate = std::floor (hardEnd) ; candidate >= minSearch; candidate -= 1.0)
                    {
                        const int h = heldAt (candidate);
                        if (h == 0)
                        {
                            bestCut = candidate;
                            bestHeld = 0;
                            break;
                        }
                        if (h < bestHeld)
                        {
                            bestHeld = h;
                            bestCut = candidate;
                        }
                    }
                    cut = bestCut;
                }
            }

            const double chunkLen = std::max (beatsPerStep, cut - cursor);
            PlannedPatternChunk chunk;
            chunk.startBeat = originBeat + cursor;
            chunk.lengthBeats = chunkLen;
            chunk.lengthSteps = stepsNeededForLength (chunkLen);
            chunk.name = partNumber == 1 ? baseName : (baseName + " (" + std::to_string (partNumber) + ")");

            for (const auto& [instId, srcLane] : localLanes)
            {
                PlannedLaneData dst;
                dst.instrumentId = instId;

                // Notes starting in [cursor, cut) plus held notes carried across cut (counted as retriggered).
                for (const auto& n : srcLane.notes)
                {
                    const double nEnd = n.startBeat + n.lengthBeats;
                    if (n.startBeat >= cursor - eps && n.startBeat < cut - eps)
                    {
                        auto copy = n;
                        copy.startBeat = std::max (0.0, n.startBeat - cursor);
                        const double clippedEnd = std::min (nEnd, cut);
                        copy.lengthBeats = std::max (minPlayableDuration, clippedEnd - n.startBeat);
                        dst.notes.push_back (std::move (copy));
                    }
                    else if (cursor > eps && n.startBeat < cursor - eps && nEnd > cursor + eps)
                    {
                        // Held note crossing into this chunk must retrigger here.
                        auto copy = n;
                        copy.startBeat = 0.0;
                        copy.lengthBeats = std::max (minPlayableDuration, std::min (nEnd, cut) - cursor);
                        dst.notes.push_back (std::move (copy));
                        ++chunk.retriggeredNotes;
                    }
                }

                // Steps in [cursor, cut)
                for (const auto& st : srcLane.steps)
                {
                    const double stBeat = static_cast<double> (st.stepIndex) * beatsPerStep;
                    if (stBeat >= cursor - eps && stBeat < cut - eps)
                    {
                        const auto localIdx = static_cast<int> (std::llround ((stBeat - cursor) / beatsPerStep));
                        if (localIdx >= 0 && localIdx < chunk.lengthSteps)
                            dst.steps.push_back ({ localIdx, st.velocity });
                    }
                }

                // Controls: carry boundary value at cursor if cursor > 0, plus points in [cursor, cut).
                for (const auto& [lane, pts] : srcLane.controls)
                {
                    std::vector<ControlPoint> cpts;
                    if (cursor > eps && ! pts.empty())
                    {
                        const float boundary = controlValueAt (pts, cursor, controllerDefault (lane));
                        cpts.push_back ({ 0.0, boundary });
                    }
                    for (const auto& pt : pts)
                    {
                        if (pt.beat >= cursor - eps && pt.beat < cut - eps)
                        {
                            const double localBeat = std::max (0.0, pt.beat - cursor);
                            if (! cpts.empty() && std::abs (cpts.back().beat - localBeat) < 1.0e-7)
                                cpts.back().value = pt.value;
                            else
                                cpts.push_back ({ localBeat, pt.value });
                        }
                    }
                    if (! cpts.empty())
                        dst.controls[lane] = std::move (cpts);
                }

                if (! dst.notes.empty() || ! dst.steps.empty() || ! dst.controls.empty())
                    chunk.lanes[instId] = std::move (dst);
            }

            chunks.push_back (std::move (chunk));
            cursor = cut;
            ++partNumber;
        }
        return chunks;
    }

    ClipMergePlan planClipMerge (const Project& song, const ClipMergeRequest& request)
    {
        ClipMergePlan plan;
        plan.targetUsesNewTrack = (request.targetTrackId == invalidId);

        if (request.outputMode == MidiOutputMode::separateTracks)
            plan.blockers.push_back ("Merge MIDI Clips requires Keep instruments or One instrument mode.");

        // 1. Validate target track if specified.
        if (request.targetTrackId != invalidId)
        {
            const auto* targetTrack = song.findTrack (request.targetTrackId);
            if (targetTrack == nullptr)
                plan.blockers.push_back ("The selected destination track no longer exists.");
            else if (! isMidiClipTrackEligible (song, targetTrack))
                plan.blockers.push_back ("The destination track \"" + targetTrack->name + "\" cannot host merged MIDI clips (audio, folder, automation or frozen track).");
            else
            {
                plan.resolvedTargetTrackId = targetTrack->id;
                plan.targetTrackName = targetTrack->name;
            }
        }
        else
        {
            plan.targetTrackName = "New MIDI track";
        }

        // 2. Validate One instrument target if selected.
        bool targetIsPitched = false;
        if (request.outputMode == MidiOutputMode::oneClipOneInstrument)
        {
            const auto* targetInst = song.findInstrument (request.targetInstrumentId);
            if (targetInst == nullptr)
                plan.blockers.push_back ("Choose a valid destination instrument for One instrument mode.");
            else
                targetIsPitched = ! isDrumInstrument (song, targetInst->id);
        }

        // 3. Deduplicate and validate selected clips in song order.
        std::set<Id> selectedSet (request.clipIds.begin(), request.clipIds.end());
        if (selectedSet.empty())
        {
            plan.blockers.push_back ("Select at least two editable MIDI pattern clips to merge.");
            return plan;
        }

        // Check for missing clip IDs.
        for (const auto id : selectedSet)
        {
            if (findClipAndTrack (song, id) == nullptr)
                plan.blockers.push_back ("One or more selected clips no longer exist in the active arrangement.");
        }

        // Check unresolved clip groups / linked track edits.
        if (! request.allowPartialGroupEdit)
        {
            const auto expanded = arrangements::withGroups (song, std::vector<Id> (selectedSet.begin(), selectedSet.end()));
            int missingGroupMembers = 0;
            for (const auto id : expanded)
                if (selectedSet.count (id) == 0)
                    ++missingGroupMembers;
            if (missingGroupMembers > 0)
                plan.blockers.push_back ("Selection contains a partial clip group (" + std::to_string (missingGroupMembers)
                                         + " grouped member(s) not selected). Select the full group or resolve grouping first.");
        }

        struct Candidate
        {
            const Track* track = nullptr;
            const Clip* clip = nullptr;
        };
        std::vector<Candidate> contributors;
        std::set<Id> contributorTracks;
        bool anySolo = std::any_of (song.tracks.begin(), song.tracks.end(), [] (const Track& t) { return t.solo; });

        for (const auto& track : song.tracks)
        {
            for (const auto& clip : track.clips)
            {
                if (selectedSet.count (clip.id) == 0)
                    continue;
                const auto* clipPat = clip.kind == ClipKind::pattern ? song.findPattern (clip.patternId) : nullptr;
                const std::string clipLabel = (clipPat != nullptr && ! clipPat->name.empty()) ? clipPat->name : track.name;
                if (clip.kind == ClipKind::audio)
                {
                    plan.blockers.push_back ("Audio clip on \"" + track.name + "\" cannot be merged as MIDI.");
                    continue;
                }
                if (clip.kind == ClipKind::automation)
                {
                    plan.blockers.push_back ("Automation clip on \"" + track.name + "\" cannot be merged as MIDI.");
                    continue;
                }
                if (clip.takeGroup != invalidId)
                {
                    plan.blockers.push_back ("Comp-generated take clip \"" + clipLabel + "\" cannot be merged directly.");
                    continue;
                }
                if (track.frozen || song.playsFrozen (track))
                {
                    plan.blockers.push_back ("Track \"" + track.name + "\" is frozen. Unfreeze it before merging its clips.");
                    continue;
                }
                if (clipPat == nullptr)
                {
                    plan.blockers.push_back ("Clip on \"" + track.name + "\" references a missing pattern.");
                    continue;
                }
                if (clip.muted)
                {
                    plan.excludedMutedClipIds.push_back (clip.id);
                    addExclusion (plan.exclusions, "Muted source clips", 1);
                    continue;
                }
                if (! std::isfinite (clip.startBeat) || ! std::isfinite (clip.lengthBeats) || clip.lengthBeats <= eps)
                {
                    plan.blockers.push_back ("Clip \"" + clipLabel + "\" has an invalid time window.");
                    continue;
                }
                contributors.push_back ({ &track, &clip });
                contributorTracks.insert (track.id);
            }
        }

        if (contributors.size() < 2)
            plan.blockers.push_back ("At least two active (unmuted) MIDI pattern clips are required to merge.");

        if (! plan.blockers.empty())
            return plan;

        // 4. Warn about track-level mute/folder/solo/automation differences that cannot all be baked into one clip.
        for (const auto trackId : contributorTracks)
        {
            const auto* tr = song.findTrack (trackId);
            if (tr == nullptr)
                continue;
            if (tr->muted)
                appendUnique (plan.warnings, "Source track \"" + tr->name + "\" is muted (track mute is not baked into merged notes).");
            if (tr->folder != invalidId)
            {
                if (const auto* f = song.findTrack (tr->folder); f != nullptr && f->muted)
                    appendUnique (plan.warnings, "Source folder \"" + f->name + "\" is muted (folder mute is not baked into merged notes).");
            }
            if (anySolo && ! tr->solo)
                appendUnique (plan.warnings, "Solo is active on other tracks; solo state is not baked into merged clips.");
        }
        if (contributorTracks.size() > 1)
            appendUnique (plan.warnings, "Track-level solo, folder and automation settings from multiple source tracks cannot all remain independent on one merged track.");

        if (request.sourcePolicy == SourceClipPolicy::keepPlaying)
            appendUnique (plan.warnings, "Keep originals playing is enabled: both the merged clip and source clips will play together (double playback).");

        // 5. Compute common musical time origin and exact audible end across all contributors.
        double origin = std::numeric_limits<double>::infinity();
        double maxEnd = -std::numeric_limits<double>::infinity();
        for (const auto& c : contributors)
        {
            origin = std::min (origin, c.clip->startBeat);
            maxEnd = std::max (maxEnd, c.clip->endBeat());
        }
        plan.originBeat = origin;
        plan.endBeat = maxEnd;
        plan.lengthBeats = std::max (0.0, maxEnd - origin);
        plan.requiredSteps = stepsNeededForLength (plan.lengthBeats);
        plan.exceedsPatternLimit = (plan.lengthBeats > maxPatternBeats + eps);

        // 6. Project every contributor clip into beat-time events.
        const bool forceStepsToNotes = (request.outputMode == MidiOutputMode::oneClipOneInstrument) || (contributors.size() > 1);
        std::vector<ScheduledClipEvents> projected;
        projected.reserve (contributors.size());
        for (size_t i = 0; i < contributors.size(); ++i)
        {
            const auto& cand = contributors[i];
            plan.contributingClipIds.push_back (cand.clip->id);
            auto ev = projectClipEvents (song, *cand.track, *cand.clip, static_cast<int> (i), origin, forceStepsToNotes);
            plan.sourceLabels.push_back (ev.sourceLabel);
            plan.convertedStepCount += ev.convertedStepCount;
            plan.excludedMutedNotes += ev.excludedMutedNotes;
            projected.push_back (std::move (ev));
        }

        if (plan.excludedMutedNotes > 0)
            addExclusion (plan.exclusions, "Muted notes inside source patterns", plan.excludedMutedNotes);
        if (plan.convertedStepCount > 0)
            appendUnique (plan.warnings, std::to_string (plan.convertedStepCount)
                                         + " rack step(s) converted to accurately positioned note events (source swing applied once).");

        // Warn about muted instruments without baking mixer/instrument mute.
        std::set<Id> seenInstruments;
        for (const auto& ev : projected)
        {
            for (const auto& [instId, _] : ev.notesByInstrument)
                seenInstruments.insert (instId);
            for (const auto& [instId, _] : ev.preservedStepsByInstrument)
                seenInstruments.insert (instId);
        }
        for (const auto instId : seenInstruments)
            if (const auto* inst = song.findInstrument (instId); inst != nullptr && inst->muted)
                appendUnique (plan.warnings, "Instrument \"" + inst->name + "\" is muted in the rack (instrument mute is not baked into merged notes).");

        // 7. Route events into destination instrument buckets in local [0, lengthBeats] coordinates.
        std::map<Id, std::vector<PlannedNote>> notesByTarget;
        std::map<Id, std::vector<PlannedStep>> stepsByTarget;
        std::map<Id, std::map<int, std::vector<PlannedControl>>> controlsByTarget;

        std::set<Id> skippedMaterialClips;
        for (const auto& ev : projected)
        {
            for (const auto& [srcInstId, notes] : ev.notesByInstrument)
            {
                const bool srcIsDrum = isDrumInstrument (song, srcInstId);
                Id dstInst = srcInstId;
                if (request.outputMode == MidiOutputMode::oneClipOneInstrument)
                {
                    if (targetIsPitched && srcIsDrum && ! request.includeDrumsInPitched)
                    {
                        plan.excludedDrumNotes += static_cast<int> (notes.size());
                        plan.skippedPlayableMaterial = true;
                        if (! notes.empty())
                            skippedMaterialClips.insert (ev.clipId);
                        continue;
                    }
                    dstInst = request.targetInstrumentId;
                }
                for (auto n : notes)
                {
                    n.startBeat = std::max (0.0, n.startBeat - origin);
                    notesByTarget[dstInst].push_back (std::move (n));
                }
            }

            for (const auto& [srcInstId, steps] : ev.preservedStepsByInstrument)
            {
                if (request.outputMode == MidiOutputMode::oneClipOneInstrument)
                    continue;   // already converted to notes above
                for (const auto& st : steps)
                    stepsByTarget[srcInstId].push_back (st);
            }

            for (const auto& [srcInstId, lanes] : ev.controlsByInstrument)
            {
                const bool srcIsDrum = isDrumInstrument (song, srcInstId);
                Id dstInst = srcInstId;
                if (request.outputMode == MidiOutputMode::oneClipOneInstrument)
                {
                    if (targetIsPitched && srcIsDrum && ! request.includeDrumsInPitched)
                        continue;
                    dstInst = request.targetInstrumentId;
                }
                for (const auto& [lane, pts] : lanes)
                {
                    if (request.outputMode == MidiOutputMode::oneClipOneInstrument
                        && request.stripProgramChanges && isBankOrProgramLane (lane))
                        continue;
                    for (auto pt : pts)
                    {
                        pt.beat = std::max (0.0, pt.beat - origin);
                        controlsByTarget[dstInst][lane].push_back (pt);
                    }
                }
            }
        }

        if (plan.excludedDrumNotes > 0)
            addExclusion (plan.exclusions, "Drum notes excluded from pitched instrument", plan.excludedDrumNotes);
        if (! skippedMaterialClips.empty())
        {
            plan.unmutedDueToExclusionsClipIds.assign (skippedMaterialClips.begin(), skippedMaterialClips.end());
            if (request.sourcePolicy == SourceClipPolicy::muteContributors)
                appendUnique (plan.warnings, std::to_string (skippedMaterialClips.size())
                                             + " source clip(s) contain excluded percussion notes and will stay unmuted so no playable material is lost.");
        }

        // 8. Analyze conflicts and materialize local lane data.
        std::map<Id, PlannedLaneData> localLanes;
        std::set<Id> allTargets;
        for (const auto& [id, _] : notesByTarget) allTargets.insert (id);
        for (const auto& [id, _] : stepsByTarget) allTargets.insert (id);
        for (const auto& [id, _] : controlsByTarget) allTargets.insert (id);

        for (const auto dstInst : allTargets)
        {
            const auto& nvec = notesByTarget[dstInst];
            const auto& cmap = controlsByTarget[dstInst];
            analyzeTargetConflicts (dstInst, nvec, cmap, plan.conflicts, plan.keyOverlaps);

            PlannedLaneData laneData;
            laneData.instrumentId = dstInst;
            laneData.notes = nvec;
            std::stable_sort (laneData.notes.begin(), laneData.notes.end(),
                              [] (const PlannedNote& a, const PlannedNote& b) { return a.startBeat < b.startBeat; });
            laneData.steps = stepsByTarget[dstInst];
            for (const auto& [lane, pts] : cmap)
            {
                auto resolved = resolveControlLane (lane, pts, request.conflictPolicy, request.preferredConflictSource);
                if (! resolved.empty())
                {
                    plan.totalControlPoints += static_cast<int> (resolved.size());
                    laneData.controls[lane] = std::move (resolved);
                }
            }
            plan.totalNotes += static_cast<int> (laneData.notes.size());
            if (plan.primaryInstrumentId == invalidId)
                plan.primaryInstrumentId = dstInst;
            localLanes[dstInst] = std::move (laneData);
        }

        if (! plan.keyOverlaps.empty())
            appendUnique (plan.warnings, std::to_string (plan.keyOverlaps.size())
                                         + " same-key overlap(s) across merged sources may retrigger on the destination instrument.");
        if (! plan.conflicts.empty())
            appendUnique (plan.warnings, std::to_string (plan.conflicts.size())
                                         + " controller/program conflict(s) detected across sources mapped to the same instrument.");

        // 9. Capacity check.
        if (plan.exceedsPatternLimit && request.overflowPolicy == OverflowPolicy::reject)
        {
            plan.blockers.push_back ("Merged span (" + std::to_string (plan.lengthBeats)
                                     + " beats) exceeds the 1,024-beat (4,096-step) single-pattern limit. Choose Split into sequential clips or Cancel.");
            return plan;
        }

        // Resolve output name.
        plan.resolvedOutputName = request.outputName;
        if (plan.resolvedOutputName.empty())
            plan.resolvedOutputName = "Merged MIDI";

        plan.chunks = splitIntoPatternChunks (localLanes, plan.originBeat, plan.lengthBeats, plan.resolvedOutputName);
        plan.chunkCount = static_cast<int> (plan.chunks.size());
        for (const auto& ch : plan.chunks)
            plan.splitRetriggeredNotes += ch.retriggeredNotes;
        if (plan.splitRetriggeredNotes > 0)
            appendUnique (plan.warnings, std::to_string (plan.splitRetriggeredNotes)
                                         + " held note(s) cross a 1,024-beat split boundary and will retrigger in the following clip.");

        plan.valid = plan.blockers.empty() && ! plan.chunks.empty();
        return plan;
    }

    ClipMergeResult applyClipMerge (Project& song, const ClipMergePlan& plan, const ClipMergeRequest& request)
    {
        ClipMergeResult res;
        if (! plan.valid || plan.chunks.empty())
        {
            res.error = plan.blockers.empty() ? "Merge plan is not valid." : plan.blockers.front();
            return res;
        }

        // Revalidate target track & contributing clips exist before any mutation.
        Id trackId = invalidId;
        if (! plan.targetUsesNewTrack)
        {
            const auto* existing = song.findTrack (plan.resolvedTargetTrackId);
            if (! isMidiClipTrackEligible (song, existing))
            {
                res.error = "Destination track is no longer valid for merged MIDI clips.";
                return res;
            }
            trackId = existing->id;
        }
        else
        {
            trackId = song.addTrack (plan.resolvedOutputName, TrackKind::midi);
            if (auto* tr = song.findTrack (trackId))
            {
                if (const auto* inst = song.findInstrument (plan.primaryInstrumentId))
                    tr->mixerChannel = inst->mixerChannel;
            }
        }
        res.trackId = trackId;
        res.selectedInstrumentId = plan.primaryInstrumentId;
        res.convertedSteps = plan.convertedStepCount;
        res.excludedDrumNotes = plan.excludedDrumNotes;

        for (const auto& chunk : plan.chunks)
        {
            const auto patId = song.addPattern (chunk.name);
            auto* pat = song.findPattern (patId);
            if (pat == nullptr)
                continue;
            pat->lengthSteps = std::clamp (chunk.lengthSteps, 1, maxPatternSteps);

            for (const auto& [instId, laneData] : chunk.lanes)
            {
                if (song.findInstrument (instId) == nullptr)
                    continue;
                if (! laneData.notes.empty())
                {
                    auto& dstNotes = pat->notes[instId];
                    dstNotes.reserve (laneData.notes.size());
                    for (const auto& pn : laneData.notes)
                    {
                        Note n;
                        n.id = song.newId();
                        n.startBeat = pn.startBeat;
                        n.lengthBeats = pn.lengthBeats;
                        n.key = std::clamp (pn.key, 0, 127);
                        n.velocity = std::clamp (pn.velocity, 0.01f, 1.0f);
                        n.release = std::clamp (pn.release, 0.0f, 1.0f);
                        n.pan = pn.pan;
                        n.finePitch = pn.finePitch;
                        n.modX = pn.modX;
                        n.modY = pn.modY;
                        n.group = static_cast<std::uint8_t> (std::clamp<int> (pn.group, 0, 15));
                        n.slide = pn.slide;
                        n.porta = pn.porta;
                        n.articulations = pn.articulations;
                        n.spelling = pn.spelling;
                        n.articulation = pn.articulation;
                        n.articulationAddOns = pn.articulationAddOns;
                        dstNotes.push_back (std::move (n));
                        ++res.notes;
                    }
                }
                if (! laneData.steps.empty())
                {
                    auto& dstSteps = pat->steps[instId];
                    dstSteps.assign (static_cast<size_t> (pat->lengthSteps), 0);
                    for (const auto& st : laneData.steps)
                        if (st.stepIndex >= 0 && st.stepIndex < pat->lengthSteps)
                            dstSteps[static_cast<size_t> (st.stepIndex)] = st.velocity;
                }
                for (const auto& [lane, pts] : laneData.controls)
                {
                    pat->controls[instId][lane] = pts;
                    res.controlPoints += static_cast<int> (pts.size());
                }
            }

            const auto clipId = song.addPatternClip (trackId, patId, chunk.startBeat);
            if (auto* clip = song.findClip (clipId))
            {
                // Preserve exact audible clip length even if pattern storage capacity rounded up to a whole step.
                clip->lengthBeats = std::max (minPlayableDuration, chunk.lengthBeats);
            }
            res.patternIds.push_back (patId);
            res.clipIds.push_back (clipId);
        }

        // Mute only contributing original clips by clip ID (never whole tracks, never source patterns,
        // and never clips containing excluded playable material).
        if (request.sourcePolicy == SourceClipPolicy::muteContributors)
        {
            std::set<Id> keepUnmuted (plan.unmutedDueToExclusionsClipIds.begin(),
                                      plan.unmutedDueToExclusionsClipIds.end());
            for (const auto id : plan.contributingClipIds)
            {
                if (keepUnmuted.count (id) != 0)
                    continue;
                if (auto* clip = song.findClip (id))
                {
                    clip->muted = true;
                    res.mutedClipIds.push_back (id);
                }
            }
        }

        song.changed();
        res.ok = true;
        std::ostringstream ss;
        ss << "Merged " << plan.contributingClipIds.size() << " MIDI clips (" << res.notes << " notes";
        if (res.controlPoints > 0)
            ss << ", " << res.controlPoints << " control points";
        if (res.excludedDrumNotes > 0)
            ss << ", " << res.excludedDrumNotes << " drum notes excluded";
        ss << ")";
        if (! res.mutedClipIds.empty())
            ss << "; muted " << res.mutedClipIds.size() << " originals";
        res.summary = ss.str();
        return res;
    }
}
