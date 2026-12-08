#pragma once

#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <vector>

namespace ms::assistant
{
    /** One action the assistant may take on the song. The schema is JSON Schema (draft 2020-12
        subset) so any tool-calling model can use it; nothing here depends on a model provider. */
    struct ToolSpec
    {
        juce::String name;
        juce::String description;
        juce::var inputSchema;
        bool editsSong = true;   ///< false for read-only tools
    };

    struct ToolResult
    {
        bool ok = false;
        juce::var data;          ///< returned to the model as JSON
        juce::String summary;    ///< one human-readable line for the change log ("Set tempo to 92 BPM")
        juce::String error;      ///< set when ok is false, worded for the model to correct itself

        static ToolResult success (juce::var d, juce::String s) { return { true, std::move (d), std::move (s), {} }; }
        static ToolResult failure (juce::String e) { return { false, {}, {}, std::move (e) }; }

        /** The text sent back to the model for this call. */
        [[nodiscard]] juce::String toModelText() const;
    };

    /** The full set of song-editing actions. Every input is validated and clamped; a bad call
        returns an error and leaves the song untouched. Callers own undo: take one snapshot
        before a run so that the whole run is one undo step. */
    class SongTools
    {
    public:
        [[nodiscard]] static const std::vector<ToolSpec>& specs();
        [[nodiscard]] static const ToolSpec* find (const juce::String& name);

        /** For calls that delete something from the song: a short phrase for a confirmation
            ("remove a bus"). Empty for every other call. */
        [[nodiscard]] static juce::String destructiveAction (const juce::String& name, const juce::var& input);

        /** Runs one tool. Never throws; unknown tools and bad input return failure(). */
        static ToolResult run (model::Project&, const juce::String& name, const juce::var& input);

        /** A compact JSON description of the song, sized for a model's context. */
        [[nodiscard]] static juce::var describeSong (const model::Project&);
    };

    /** "C4" = 60, "F#2", "Bb3"; also accepts a plain MIDI number. Returns -1 if invalid. */
    [[nodiscard]] int parseKey (const juce::var&);
    [[nodiscard]] juce::String keyName (int midiKey);
}
