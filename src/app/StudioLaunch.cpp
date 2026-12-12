// Clip launcher on the Studio (ADR-0086): launches write into the arrangement a little ahead of
// the playhead; the whole performance is one undo step once the transport stops.
#include "Studio.h"

#include <algorithm>
#include <cmath>

namespace ms::app
{
    namespace
    {
        constexpr double lookaheadSeconds = 0.12;   // a launch needs this much time to reach the engine
        constexpr double writeAheadBars = 2.0;      // copies are written this far past the playhead

        juce::String trackLabel (const model::Track& t) { return juce::String::fromUTF8 (t.name.c_str()); }
    }

    double Studio::launchPoint() const
    {
        const auto beat = playhead();
        if (! isPlaying())
            return model::launch::nextPoint (song, beat, song.launchSync, 0.0);
        const auto ahead = lookaheadSeconds * song.tempoAt (beat) / 60.0;
        return model::launch::nextPoint (song, beat, song.launchSync, ahead);
    }

    void Studio::beginPerformance()
    {
        if (launchActive)
            return;
        launchBefore = song;
        launchBefore.clearListeners();
        launchLoopWas = song.loopEnabled;
        song.loopEnabled = false;   // the copies follow the playhead forward, so the loop is off while performing
        launchActive = true;
    }

    void Studio::abandonPerformance() noexcept
    {
        model::launch::finish (launchState);
        launchActive = false;
    }

    void Studio::endPerformance()
    {
        if (! launchActive)
            return;
        launchActive = false;
        song.loopEnabled = launchLoopWas;
        const bool wrote = ! launchState.empty();
        if (song.keepPerformance && wrote)
        {
            model::launch::finish (launchState);
            checkpointFrom (std::move (launchBefore));
            setMessage ("Performance kept in the arrangement. Undo takes it out.");
        }
        else
        {
            model::launch::discard (song, launchState);
            if (wrote)
                setMessage ("Performance discarded: the arrangement is as it was.");
        }
        launchBefore = model::Project();
        changed();
    }

    void Studio::pollLaunch()
    {
        if (! launchActive)
            return;
        if (! isPlaying())
        {
            endPerformance();
            return;
        }
        const auto until = playhead() + writeAheadBars * model::launch::beatsPerBar (song);
        if (model::launch::extend (song, launchState, until) > 0)
            changed();
    }

    void Studio::launchSlot (model::Id trackId, int slot)
    {
        const auto* track = song.findTrack (trackId);
        if (track == nullptr)
            return;
        if (track->launchSlots.count (slot) == 0)
        {
            setMessage ("That slot is empty. Right-click a clip in the arrangement to put it in a slot.");
            return;
        }
        if (const auto* playing = launchState.on (trackId); playing != nullptr && playing->slot == slot)
        {
            stopLaunchTrack (trackId);
            return;
        }
        const auto label = trackLabel (*track);
        const bool wasPlaying = isPlaying();
        beginPerformance();
        const auto at = launchPoint();
        if (! model::launch::start (song, launchState, trackId, slot, at))
            return;
        (void) model::launch::extend (song, launchState, std::max (at, playhead()) + writeAheadBars * model::launch::beatsPerBar (song));
        changed();
        if (! wasPlaying)
            togglePlay();
        setMessage (label + ": slot " + juce::String (slot + 1) + (song.launchSync == model::LaunchQuantize::off ? " playing." : " starts on the next "
                    + juce::String (song.launchSync == model::LaunchQuantize::beat ? "beat." : "bar.")));
    }

    void Studio::launchScene (int slot)
    {
        const bool any = std::any_of (song.tracks.begin(), song.tracks.end(),
                                      [slot] (const model::Track& t) { return t.launchSlots.count (slot) > 0; });
        if (! any)
        {
            setMessage ("No track has a clip in slot " + juce::String (slot + 1) + ".");
            return;
        }
        const bool wasPlaying = isPlaying();
        beginPerformance();
        const auto at = launchPoint();
        std::vector<model::Id> ids;
        for (const auto& t : song.tracks)
            ids.push_back (t.id);
        for (const auto id : ids)
        {
            const auto* t = song.findTrack (id);
            if (t != nullptr && t->launchSlots.count (slot) > 0)
                (void) model::launch::start (song, launchState, id, slot, at);
            else
                (void) model::launch::stop (song, launchState, id, at);
        }
        (void) model::launch::extend (song, launchState, std::max (at, playhead()) + writeAheadBars * model::launch::beatsPerBar (song));
        changed();
        if (! wasPlaying)
            togglePlay();
        setMessage ("Scene " + juce::String (slot + 1) + " launched.");
    }

    void Studio::stopLaunchTrack (model::Id trackId)
    {
        if (! launchActive || launchState.on (trackId) == nullptr)
            return;
        if (model::launch::stop (song, launchState, trackId, launchPoint()))
            changed();
    }

    void Studio::stopAllLaunches()
    {
        if (! launchActive || launchState.playing.empty())
            return;
        const auto at = launchPoint();
        std::vector<model::Id> ids;
        for (const auto& pl : launchState.playing)
            ids.push_back (pl.track);
        for (const auto id : ids)
            (void) model::launch::stop (song, launchState, id, at);
        changed();
        setMessage ("Every slot stops at the next launch point.");
    }

    int Studio::fillLaunchSlots()
    {
        auto before = song;
        const auto filled = model::launch::fillSlots (song);
        if (filled == 0)
        {
            setMessage ("No new clips to put in slots: every track's clips already have one, or its slots are full.");
            return 0;
        }
        checkpointFrom (std::move (before));
        changed();
        setMessage (juce::String (filled) + (filled == 1 ? " slot" : " slots") + " filled from the arrangement.");
        return filled;
    }

    bool Studio::putClipInSlot (model::Id clipId, int slot)
    {
        model::Track* owner = nullptr;
        const auto* clip = song.findClip (clipId, &owner);
        if (clip == nullptr || owner == nullptr)
            return false;
        if (! model::launch::canHold (song, *clip))
        {
            setMessage ("Only pattern and audio clips can go in a launcher slot.");
            return false;
        }
        if (slot < 0)
        {
            slot = 0;
            while (slot < model::launch::slotCount && owner->launchSlots.count (slot) > 0)
                ++slot;
            if (slot >= model::launch::slotCount)
            {
                setMessage ("Every slot on " + trackLabel (*owner) + " is taken. Clear one first.");
                return false;
            }
        }
        auto before = song;
        const auto trackId = owner->id;
        const auto copy = *clip;
        if (! model::launch::setSlot (song, trackId, slot, copy))
            return false;
        checkpointFrom (std::move (before));
        changed();
        setMessage ("Clip put in slot " + juce::String (slot + 1) + " of " + trackLabel (*song.findTrack (trackId)) + ".");
        return true;
    }

    void Studio::clearLaunchSlot (model::Id trackId, int slot)
    {
        auto before = song;
        if (launchActive)
            stopLaunchTrack (trackId);
        if (! model::launch::clearSlot (song, trackId, slot))
            return;
        checkpointFrom (std::move (before));
        changed();
    }

    void Studio::setLaunchSync (model::LaunchQuantize sync)
    {
        if (sync == model::LaunchQuantize::loop)
            sync = model::LaunchQuantize::bar;
        if (song.launchSync == sync)
            return;
        checkpoint();
        song.launchSync = sync;
        changed();
    }

    void Studio::setKeepPerformance (bool keep)
    {
        if (song.keepPerformance == keep)
            return;
        checkpoint();
        song.keepPerformance = keep;
        changed();
    }
}
