#include <ms/model/Files.h>

#include <algorithm>

namespace ms::model::files
{
    namespace
    {
        void visitPath (std::string& path, const std::function<void (std::string&)>& visit)
        {
            if (! path.empty())
                visit (path);
        }

        void visitClip (Clip& c, const std::function<void (std::string&)>& visit)
        {
            visitPath (c.audioFile, visit);
            visitPath (c.tempoSourceFile, visit);
            if (c.pitchEdit)
            {
                visitPath (c.pitchEdit->sourceFile, visit);
                visitPath (c.pitchEdit->renderedFile, visit);
            }
        }

        void visitTracks (std::vector<Track>& tracks, const std::function<void (std::string&)>& visit)
        {
            for (auto& t : tracks)
            {
                for (auto& c : t.clips)
                    visitClip (c, visit);
                for (auto& slot : t.launchSlots)
                    visitClip (slot.second, visit);
                for (auto& group : t.takeGroups)
                    for (auto& take : group.takes)
                        for (auto& c : take.clips)
                            visitClip (c, visit);
                for (auto& stem : t.frozenStems)
                    visitPath (stem.file, visit);
                visitPath (t.lockedAudio, visit);
            }
        }
    }

    void forEachPath (Project& p, const std::function<void (std::string&)>& visit)
    {
        for (auto& i : p.instruments)
        {
            visitPath (i.sampler.file, visit);
            for (auto& z : i.sampler.zones)
                visitPath (z.file, visit);
            visitPath (i.soundFont, visit);
            if (i.drummer)
                for (auto& pad : i.drummer->pads)
                    for (auto& layer : pad.layers)
                        visitPath (layer.file, visit);
        }
        visitTracks (p.tracks, visit);
        for (auto& a : p.otherArrangements)
            visitTracks (a.tracks, visit);
        for (auto& pad : p.looper.pads)
        {
            visitPath (pad.audioFile, visit);
            for (auto& layer : pad.undoLayers)
                visitPath (layer, visit);
            for (auto& layer : pad.redoLayers)
                visitPath (layer, visit);
        }
        if (p.video)
            visitPath (p.video->file, visit);
        for (auto& ch : p.mixer)
            for (auto& fx : ch.effects)
            {
                visitPath (fx.irPathA, visit);
                visitPath (fx.irPathB, visit);
            }
    }

    std::vector<std::string> paths (const Project& p)
    {
        std::vector<std::string> out;
        auto copy = p;
        copy.clearListeners();
        forEachPath (copy, [&out] (std::string& path)
        {
            if (std::find (out.begin(), out.end(), path) == out.end())
                out.push_back (path);
        });
        return out;
    }
}
