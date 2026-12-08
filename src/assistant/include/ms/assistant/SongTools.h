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
        bool needsHost = false;  ///< works on the running app (transport, files, devices), see StudioHost
        bool heavy = false;      ///< renders audio: the app runs it on a copy of the song, off the UI thread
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

    /** One mix stage (ADR-0049): the mix as it was when the stage started, so it can be put back. */
    struct MixStage
    {
        juce::String label;
        juce::int64 startedAt = 0;   ///< ms since 1970
        bool committed = false;
        juce::String summary;        ///< what changed, filled in on commit
        model::Project before;
    };

    /** A plugin the app's scanner loaded successfully (ADR-0050). */
    struct PluginChoice
    {
        juce::String name, vendor, format, path;
        bool instrument = false;
    };

    /** What the co-producer can do outside the song itself: transport, saving, undo and the
        audio device (ADR-0047). The app implements it; it is called on the thread that owns
        the song. Methods that act return an empty string on success, or what went wrong. */
    class StudioHost
    {
    public:
        virtual ~StudioHost() = default;

        /** { playing, recording, bar, beat_in_bar, seconds, bpm, time_signature, loop }. */
        [[nodiscard]] virtual juce::var transportState() = 0;
        virtual juce::String play() = 0;
        virtual juce::String stop() = 0;
        /** Starts recording on the armed track (or stops a recording in progress). */
        virtual juce::String record() = 0;
        virtual juce::String goToBeat (double beat) = 0;
        /** Saves to the song's file; fails for a song that was never saved. */
        virtual juce::String save() = 0;
        virtual juce::String undo() = 0;
        virtual juce::String redo() = 0;
        /** The audio device's active inputs, in order (1-based in what the user sees). */
        [[nodiscard]] virtual std::vector<std::string> inputs() = 0;
        /** { playing, momentary_lufs, short_term_lufs, integrated_lufs, true_peak_dbtp, ... } of the
            master as it plays now. */
        [[nodiscard]] virtual juce::var liveLevels() = 0;
        /** The co-producer's mix stages for the open song (kept by the app, outside undo). */
        [[nodiscard]] virtual std::vector<MixStage>& mixStages() = 0;
        /** The scanned plugins that load (instruments and effects). */
        [[nodiscard]] virtual std::vector<PluginChoice> plugins() = 0;
        /** Runs one of the `heavy` analysis tools (they render audio). */
        virtual ToolResult analyse (const juce::String& tool, const juce::var& input) = 0;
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

        /** Runs one tool. Never throws; unknown tools and bad input return failure(). Tools with
            needsHost fail without a host. */
        static ToolResult run (model::Project&, const juce::String& name, const juce::var& input, StudioHost* host = nullptr);

        /** A compact JSON description of the song, sized for a model's context. */
        [[nodiscard]] static juce::var describeSong (const model::Project&);
    };

    /** "C4" = 60, "F#2", "Bb3"; also accepts a plain MIDI number. Returns -1 if invalid. */
    [[nodiscard]] int parseKey (const juce::var&);
    [[nodiscard]] juce::String keyName (int midiKey);
}
