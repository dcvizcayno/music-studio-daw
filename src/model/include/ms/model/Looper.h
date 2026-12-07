#pragma once

#include "Project.h"

#include <string>
#include <vector>

/** Looper helpers that need no audio: performance capture, pad layers and the tempo a
    free first loop implies. See ADR-0037. */
namespace ms::model::looper
{
    /** A pad started or stopped sounding, on the looper clock (which runs on from where
        the transport started, so it is a straight timeline for the performance). */
    struct PadEvent
    {
        int pad = 0;
        bool started = false;
        double beat = 0.0;        ///< when it started or stopped
        double anchorBeat = 0.0;  ///< started: where the loop's first beat lies (at or before `beat`)
    };

    /** A pad's audio changed (a new recording or an overdub) from `beat` on. */
    struct FileChange
    {
        int pad = 0;
        double beat = 0.0;
        std::string file;
    };

    /** A stretch of time a pad sounded with one file. */
    struct Window
    {
        int pad = 0;
        double fromBeat = 0.0, toBeat = 0.0;
        double anchorBeat = 0.0;
        std::string file;
    };

    /** Turns events into windows per pad, in pad then time order. Windows still open close
        at `endBeat`; a window is split where its pad's file changes. `initialFiles` are the
        pads' files when the performance began. Windows with no file or no length are dropped. */
    [[nodiscard]] std::vector<Window> windows (const std::vector<PadEvent>&, const std::vector<FileChange>&,
                                               double endBeat, const std::vector<std::string>& initialFiles);

    struct TempoGuess
    {
        int bars = 1;
        double bpm = 120.0;
    };

    /** The bar count (1, 2, 4, 8 or 16) and tempo for a free loop of `seconds`: the fewest
        bars that give 80 BPM or more, so the tempo lands in 80..160 when it can. */
    [[nodiscard]] TempoGuess inferTempo (double seconds, int beatsPerBar);

    /** An overdub: the pad's current file goes on its undo list and `file` takes over. */
    void pushLayer (LooperPad&, std::string file);
    /** Back to the file before the last layer. False when there is none. */
    bool undoLayer (LooperPad&);
    bool redoLayer (LooperPad&);
}
