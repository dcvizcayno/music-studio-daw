#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>

namespace ms::app
{
    /** The piano roll's notes as a Standard MIDI File (ADR-0067, FL's "Export as MIDI file"):
        one instrument in one pattern, type 1, 480 ticks per quarter note. Track 1 holds the
        song's base tempo (tempo changes belong to the arrangement, not to a pattern) and time signature, track 2 (named after the instrument) its notes and
        controller lanes. Notes play on the instrument's MIDI channel, each note colour one
        channel up from it; a General MIDI drum kit uses channel 10. Release velocities go on
        the note-offs. Muted notes and slide notes (which make no sound of their own) are left
        out. */
    [[nodiscard]] juce::MidiFile pianoRollMidi (const model::Project&, model::Id pattern, model::Id instrument);

    /** Writes pianoRollMidi() to a .mid file (replacing it). */
    [[nodiscard]] core::Result exportPianoRollMidi (const model::Project&, model::Id pattern, model::Id instrument, const juce::File&);
}
