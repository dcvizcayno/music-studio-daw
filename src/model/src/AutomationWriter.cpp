#include "ms/model/AutomationWriter.h"

#include <algorithm>

namespace ms::model
{
    void AutomationWriter::start (double beat, float value)
    {
        writing = true;
        fromBeat = lastBeat = beat;
        points.clear();
        points.push_back ({ beat, value, 0.0f });
    }

    void AutomationWriter::record (double beat, float value)
    {
        if (beat < lastBeat)
            return;
        if (! points.empty() && beat - points.back().beat < 1.0e-6)
            points.back().value = value;
        else if (points.size() < AutomationLane::maxPoints)
            points.push_back ({ beat, value, 0.0f });
        lastBeat = beat;
    }

    void AutomationWriter::finish()
    {
        if (! writing)
            return;
        writing = false;
        if (points.empty())
            return;
        done = std::move (points);
        points.clear();
        doneFrom = fromBeat;
        doneTo = std::max (fromBeat, lastBeat);
        finished = true;
    }

    bool AutomationWriter::tick (AutomationMode mode, bool playing, double beat, float liveValue, bool touched)
    {
        if (mode == AutomationMode::read || mode == AutomationMode::off || mode == AutomationMode::trim)
        {
            finish();
            latched = false;
            return finished;
        }

        if (! playing)
        {
            finish();   // a stop ends Latch and Write passes (and a Touch still held)
            latched = false;
            return finished;
        }

        // The loop jumped back (or the playhead was moved): close this pass, maybe start another.
        if (writing && beat + 1.0e-6 < lastBeat)
            finish();

        switch (mode)
        {
            case AutomationMode::write:
                if (! writing && ! finished)
                    start (beat, liveValue);
                else if (writing)
                    record (beat, liveValue);
                break;
            case AutomationMode::touch:
                if (touched)
                {
                    if (! writing && ! finished)
                        start (beat, liveValue);
                    else if (writing)
                        record (beat, liveValue);
                }
                else if (writing)
                {
                    record (beat, liveValue);
                    finish();
                }
                break;
            case AutomationMode::latch:
                if (touched)
                    latched = true;
                if (latched)
                {
                    if (! writing && ! finished)
                        start (beat, liveValue);
                    else if (writing)
                        record (beat, liveValue);
                }
                break;
            case AutomationMode::read:
            case AutomationMode::off:
            case AutomationMode::trim:
                break;
        }
        return finished;
    }

    void AutomationWriter::commitTo (AutomationLane& lane, float tolerance)
    {
        if (! finished)
            return;
        finished = false;
        auto pass = thinAutomation (done, tolerance);
        if (pass.size() == 1 && doneTo > doneFrom)
            pass.push_back ({ doneTo, pass.front().value, 0.0f });   // a held value covers its whole range
        lane.replaceRange (doneFrom, doneTo, pass, true);
        lane.cover (doneFrom, doneTo);   // what was written plays, also past a resized end (ADR-0222)
        done.clear();
    }

    void AutomationWriter::cancel() noexcept
    {
        writing = finished = latched = false;
        points.clear();
        done.clear();
    }
}
