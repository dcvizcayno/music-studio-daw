#pragma once

#include <ms/model/Notation.h>

#include <array>
#include <string>
#include <vector>

/** Musical analysis of notes (ADR-0025): which hand plays each note of a piano part, and
    which chord sounds in each stretch of time. Pure model code; the score view, the
    "split into hands" command and the co-producer's analysis tools use it. */
namespace ms::model::analysis
{
    /** Assigns every note to a hand: true = right hand. Notes that start together are
        split at one pitch (the left hand always takes the lower ones); a Viterbi search
        picks the splits that keep each hand within a playable stretch, near its usual
        register and moving as little as possible. Same order as the input. */
    [[nodiscard]] std::vector<bool> splitHands (const std::vector<Note>&);

    /** Splits a piano part between two instruments: the left-hand notes of every pattern
        move to a new copy of the instrument (named "<name> left hand", same sound, channel and
        pedal and controller lanes); the right hand stays. Returns the new instrument, or
        invalidId when the instrument is missing, a drum kit, or has no left-hand notes. */
    Id splitIntoHands (Project&, Id instrument);

    struct Chord
    {
        int root = -1;            ///< pitch class 0..11, -1 = no chord
        std::string quality;      ///< "", "m", "dim", "aug", "sus2", "sus4", "7", "maj7", "m7", "m7b5", "dim7", "6", "m6"
        int bass = -1;            ///< lowest sounding pitch class (for slash chords), -1 = none
        double strength = 0.0;    ///< 0..1: how much of the sound the chord explains

        [[nodiscard]] bool valid() const noexcept { return root >= 0; }
    };

    /** The chord that best explains duration-weighted pitch classes. */
    [[nodiscard]] Chord detectChord (const std::array<double, 12>& weights, int lowestPc = -1);

    /** Chord name spelled for a key, e.g. "Bb", "F#m7", "C/E". Empty for no chord. */
    [[nodiscard]] std::string chordName (const Chord&, notation::Key key);

    /** The chord in each window of `windowBeats` from beat 0 to `lengthBeats`. */
    [[nodiscard]] std::vector<Chord> chordsOver (const std::vector<Note>&, double lengthBeats, double windowBeats);

    /** A note name such as "C#4" (spelled for the key). */
    [[nodiscard]] std::string noteName (int key, notation::Key);
}
