#include <ms/model/Looper.h>

#include <algorithm>
#include <cmath>
#include <map>

namespace ms::model::looper
{
    std::vector<Window> windows (const std::vector<PadEvent>& events, const std::vector<FileChange>& changes,
                                 double endBeat, const std::vector<std::string>& initialFiles)
    {
        struct Open { double from = 0.0, anchor = 0.0; };
        std::map<int, Open> open;
        std::vector<Window> raw;
        for (const auto& e : events)
        {
            if (e.pad < 0)
                continue;
            const auto it = open.find (e.pad);
            if (e.started)
            {
                if (it == open.end())
                    open[e.pad] = { e.beat, std::min (e.anchorBeat, e.beat) };
            }
            else if (it != open.end())
            {
                raw.push_back ({ e.pad, it->second.from, std::max (it->second.from, e.beat), it->second.anchor, {} });
                open.erase (it);
            }
        }
        for (const auto& [pad, o] : open)
            raw.push_back ({ pad, o.from, std::max (o.from, endBeat), o.anchor, {} });

        auto fileAt = [&] (int pad, double beat)
        {
            std::string file = pad < static_cast<int> (initialFiles.size()) ? initialFiles[static_cast<size_t> (pad)] : std::string();
            double best = -1.0e300;
            for (const auto& c : changes)
                if (c.pad == pad && c.beat <= beat + 1.0e-9 && c.beat >= best)
                {
                    best = c.beat;
                    file = c.file;
                }
            return file;
        };

        std::vector<Window> out;
        for (const auto& w : raw)
        {
            // Cut points: the window's ends and every change of file strictly inside it.
            std::vector<double> cuts { w.fromBeat };
            for (const auto& c : changes)
                if (c.pad == w.pad && c.beat > w.fromBeat + 1.0e-9 && c.beat < w.toBeat - 1.0e-9)
                    cuts.push_back (c.beat);
            std::sort (cuts.begin(), cuts.end());
            cuts.push_back (w.toBeat);
            for (size_t i = 0; i + 1 < cuts.size(); ++i)
            {
                Window piece = w;
                piece.fromBeat = cuts[i];
                piece.toBeat = cuts[i + 1];
                piece.file = fileAt (w.pad, piece.fromBeat);
                if (! piece.file.empty() && piece.toBeat > piece.fromBeat + 1.0e-9)
                    out.push_back (std::move (piece));
            }
        }
        std::stable_sort (out.begin(), out.end(), [] (const Window& a, const Window& b)
                          { return a.pad != b.pad ? a.pad < b.pad : a.fromBeat < b.fromBeat; });
        return out;
    }

    TempoGuess inferTempo (double seconds, int beatsPerBar)
    {
        // The fewest bars that give 80 BPM or more (so 80..160 when that is reachable).
        TempoGuess guess;
        if (! (seconds > 0.0) || beatsPerBar <= 0)
            return guess;
        for (const int bars : { 1, 2, 4, 8, 16 })
        {
            guess = { bars, bars * beatsPerBar * 60.0 / seconds };
            if (guess.bpm >= 80.0)
                break;
        }
        guess.bpm = std::clamp (guess.bpm, 20.0, 999.0);
        return guess;
    }

    void pushLayer (LooperPad& pad, std::string file)
    {
        if (! pad.audioFile.empty())
            pad.undoLayers.push_back (pad.audioFile);
        if (pad.undoLayers.size() > LooperPad::maxLayers)
            pad.undoLayers.erase (pad.undoLayers.begin());
        pad.redoLayers.clear();
        pad.audioFile = std::move (file);
    }

    bool undoLayer (LooperPad& pad)
    {
        if (pad.undoLayers.empty())
            return false;
        pad.redoLayers.push_back (pad.audioFile);
        pad.audioFile = pad.undoLayers.back();
        pad.undoLayers.pop_back();
        return true;
    }

    bool redoLayer (LooperPad& pad)
    {
        if (pad.redoLayers.empty())
            return false;
        pad.undoLayers.push_back (pad.audioFile);
        pad.audioFile = pad.redoLayers.back();
        pad.redoLayers.pop_back();
        return true;
    }
}
