#pragma once

#include <ms/assistant/SongTools.h>

#include <atomic>

namespace ms::app
{
    /** Runs one of the co-producer's analysis tools (analyze_levels, analyze_frequency,
        analyze_stereo, analyze_transients, analyze_masking; ADR-0048). They render audio, so
        call this with a copy of the song, off the message thread. Never throws. */
    [[nodiscard]] assistant::ToolResult runAnalysisTool (const model::Project&, const juce::String& name,
                                                         const juce::var& input, const std::atomic<bool>& cancel);
}
