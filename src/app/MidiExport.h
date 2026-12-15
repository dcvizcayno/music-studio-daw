#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>

namespace ms::app
{
    /** The piano roll's notes as a Standard MIDI File (ADR-0068, FL's "Export as MIDI file"):
        one instrument in one pattern, type 1, 480 ticks per quarter note. Track 1 holds the
        song's base tempo (tempo changes belong to the arrangement, not to a pattern) and time signature, track 2 (named after the instrument) its notes and
        controller lanes. Notes play on the instrument's MIDI channel, each note colour one
        channel up from it; a General MIDI drum kit uses channel 10. Release velocities go on
        the note-offs. Muted notes and slide notes (which make no sound of their own) are left
        out. */
    [[nodiscard]] juce::MidiFile pianoRollMidi (const model::Project&, model::Id pattern, model::Id instrument);

    /** Writes pianoRollMidi() to a .mid file (replacing it). */
    [[nodiscard]] core::Result exportPianoRollMidi (const model::Project&, model::Id pattern, model::Id instrument, const juce::File&);

    /** Stage C4 (ADR-0150): Converts monophonic vocal PitchTune notes for `clipId` into a new
        tempo-map-aligned Pattern, Synth instrument, and arrangement MIDI track.
        When `includePitchBend` is true, writes residual cent offsets & curve anchors to
        `model::pitchBendLane` using a +/-2 semitone range with explicit 0.5 center reset at each note off. */
    struct VocalMidiBuildResult
    {
        model::Id patternId = model::invalidId;
        model::Id instrumentId = model::invalidId;
        model::Id trackId = model::invalidId;
        int noteCount = 0;
    };
    [[nodiscard]] VocalMidiBuildResult buildVocalMidiPattern (model::Project& song, model::Id clipId,
                                                              const std::vector<model::PitchTuneNote>& notes,
                                                              bool includePitchBend = false);
}
