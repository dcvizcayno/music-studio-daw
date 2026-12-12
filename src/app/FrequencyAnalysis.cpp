#include "FrequencyAnalysis.h"

#include <ms/model/Stage.h>

#include <algorithm>
#include <set>

namespace ms::app::frequency
{
    namespace
    {
        /** The channel, the buses it feeds (outputs and sends, followed through) and the master. */
        std::set<int> audibleFrom (const model::Project& p, int channel)
        {
            std::set<int> keep { 0 };
            std::vector<int> todo { channel };
            while (! todo.empty())
            {
                const auto c = todo.back();
                todo.pop_back();
                if (c <= 0 || c >= static_cast<int> (p.mixer.size()) || ! keep.insert (c).second)
                    continue;
                const auto& m = p.mixer[static_cast<size_t> (c)];
                todo.push_back (m.output);
                for (const auto& s : m.sends)
                    if (! s.muted)
                        todo.push_back (s.target);
            }
            return keep;
        }
    }

    core::Result renderChannel (const model::Project& song, int channel, double fromBeat, double toBeat,
                                analysis::Clip& out, const std::atomic<bool>* cancel)
    {
        if (channel <= 0 || channel >= static_cast<int> (song.mixer.size()))
            return core::Result::failure ("no mixer channel with that number");
        auto copy = song;
        const auto keep = audibleFrom (copy, channel);
        for (int c = 1; c < static_cast<int> (copy.mixer.size()); ++c)
        {
            auto& m = copy.mixer[static_cast<size_t> (c)];
            m.solo = false;
            if (! keep.contains (c))
                m.muted = true;
        }
        copy.mixer[static_cast<size_t> (channel)].muted = false;
        for (auto& t : copy.tracks)
            t.solo = false;
        for (auto& pad : copy.looper.pads)
            pad.gain = 0.0f;
        return analysis::render (copy, std::nullopt, fromBeat, toBeat, out, cancel);
    }

    std::optional<model::frequency::Clash> worstBand (const analysis::Masking& m, int a, int b)
    {
        // Only bands where both parts really play count: each within 20 dB of its own loudest band,
        // so filter leakage next to a loud band is never reported as a clash.
        float loudestA = -200.0f, loudestB = -200.0f;
        for (const auto& o : m.bands)
        {
            loudestA = std::max (loudestA, o.aDb);
            loudestB = std::max (loudestB, o.bDb);
        }
        const analysis::Overlap* worst = nullptr;
        for (const auto& o : m.bands)
        {
            if (o.aDb < -50.0f || o.bDb < -50.0f || o.aDb < loudestA - 20.0f || o.bDb < loudestB - 20.0f)
                continue;
            if (worst == nullptr || o.overlap > worst->overlap
                || (o.overlap == worst->overlap && std::min (o.aDb, o.bDb) > std::min (worst->aDb, worst->bDb)))
                worst = &o;
        }
        if (worst == nullptr || worst->overlap < reportFrom)
            return std::nullopt;
        return model::frequency::Clash { a, b, { worst->lowHz, worst->highHz }, worst->overlap };
    }

    core::Result findClashes (const model::Project& song, int channel, double fromBeat,
                              std::vector<model::frequency::Clash>& out, const std::atomic<bool>* cancel,
                              const std::function<void (float)>& progress)
    {
        out.clear();
        const auto end = song.contentEndBeat();
        if (end <= 0.0)
            return core::Result::failure ("the song has no clips yet");
        if (fromBeat < 0.0 || fromBeat >= end - 0.5)
            fromBeat = 0.0;
        const auto toBeat = std::min (end, song.beatAt (song.secondsAt (fromBeat) + listenSeconds));

        auto others = model::stage::stageChannels (song);
        others.erase (std::remove (others.begin(), others.end(), channel), others.end());
        if (others.empty())
            return core::Result::failure ("no other part plays, so nothing can clash");

        analysis::Clip mine;
        if (auto r = renderChannel (song, channel, fromBeat, toBeat, mine, cancel); r.failed())
            return r;
        if (analysis::levels (mine).peakDbfs < -60.0f)
            return core::Result::failure ("this part is silent in the checked range; move the playhead to where it plays");

        for (size_t i = 0; i < others.size(); ++i)
        {
            if (cancel != nullptr && cancel->load())
                return core::Result::failure ("stopped");
            if (progress)
                progress (static_cast<float> (i + 1) / static_cast<float> (others.size() + 1));
            analysis::Clip theirs;
            if (renderChannel (song, others[i], fromBeat, toBeat, theirs, cancel).failed())
                continue;   // a channel that cannot render (silent, nothing in range) cannot clash
            if (const auto clash = worstBand (analysis::masking (mine, theirs), channel, others[i]))
                out.push_back (*clash);
        }
        std::sort (out.begin(), out.end(), [] (const auto& x, const auto& y) { return x.amount > y.amount; });
        if (out.size() > static_cast<size_t> (maxClashes))
            out.resize (static_cast<size_t> (maxClashes));
        if (progress)
            progress (1.0f);
        return core::Result::success();
    }
}
