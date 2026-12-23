#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_core/juce_core.h>

namespace ms::app
{
    /** Song files (.mssong): human-readable JSON with a format version, so later
        versions can migrate old files. Audio stays in separate WAV files referenced
        by absolute path (relative paths and project bundles come later, ADR-0007). */
    inline constexpr int songFormatVersion = 4;  // 2: built-in effects, sends, channel outputs. 3: automation
                                                 // 4: factory groups and chains (ADR-0215)
    /** The version a song is written as: 4 only when it holds something an older build would
        silently lose, else 3, so other songs still open there (ADR-0215). */
    [[nodiscard]] int songFormatVersionFor (const model::Project&) noexcept;
    inline constexpr const char* songFileExtension = ".mssong";

    /** Song-level data that lives in the file but outside the model and its undo history,
        such as the co-producer's chats (ADR-0046). Each key is written at the root of the
        file; keys the model already uses are ignored. */
    inline constexpr const char* extraKeys[] = { "assistantChats" };

    [[nodiscard]] juce::String projectToJson (const model::Project&, const juce::var& extras = {});
    /** extras, when given, receives an object holding the extraKeys found in the file. */
    [[nodiscard]] core::Result projectFromJson (const juce::String& json, model::Project& out, juce::var* extras = nullptr);

    [[nodiscard]] core::Result saveProject (const model::Project&, const juce::File&, const juce::var& extras = {});
    [[nodiscard]] core::Result loadProject (const juce::File&, model::Project& out, juce::var* extras = nullptr);

    /** Channel states (FL's saved mixer track states, ADR-0069): one mixer channel's sound in a
        file of its own: name, fader, pan, effects with their settings and plugin states, EQ and
        the other channel controls. Never its routing (output, sends, sidechain keys), mute, solo
        or dock, which belong to the song it came from. */
    inline constexpr const char* channelStateExtension = ".mschannel";
    inline constexpr int channelStateVersion = 1;
    [[nodiscard]] core::Result saveChannelState (const model::MixerChannel&, const juce::File&);
    /** Fills `out` (effect ids are invalidId: give them fresh ones before adding to a song). */
    [[nodiscard]] core::Result loadChannelState (const juce::File&, model::MixerChannel& out);

    /** One chord of the chord lane as JSON and back (ADR-0070, ADR-0073), as the song file
        writes it: defaults are left out, out-of-range values read back as their defaults.
        Saved progressions use the same form. */
    [[nodiscard]] juce::var chordToVar (const model::ChordSymbol&);
    [[nodiscard]] model::ChordSymbol chordFromVar (const juce::var&);

    /** "Save new version" (FL's Ctrl+N, ADR-0064): the song's next numbered file in the same
        folder that does not exist yet. "Song.mssong" gives "Song_2.mssong", "Song_2" gives
        "Song_3", skipping numbers already taken. */
    [[nodiscard]] juce::File nextVersionFile (const juce::File& song);
}
