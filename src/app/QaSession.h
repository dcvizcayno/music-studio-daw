#pragma once

#include <juce_core/juce_core.h>

namespace ms::app
{
    class Studio;

    /** --qa-session <stems folder> <out folder> [--model <name>]: a headless QA pass on real
        stems, for testers without a person at the mouse. It builds a song the way the app does
        (New Song with song info, Import Audio per stem, typed tempo), then renders the mix,
        routing, effects and mastering variants to <out folder> with a report.json of what it
        did and what the exporter measured. The stems are only read. With --model, it also asks
        the co-producer (a local model through Ollama on localhost) to add an instrument. */
    struct QaSessionArgs
    {
        juce::File stems, out;
        juce::String model;   ///< empty: skip the co-producer step
        double bpm = 0.0;     ///< 0: keep the app's default
        juce::String title, key, date, credit;
    };

    /** Runs the pass on `studio` (which it replaces with the QA song). Returns false on a
        failure that stopped it; the report says what got done. */
    bool runQaSession (Studio& studio, const QaSessionArgs& args);
}
