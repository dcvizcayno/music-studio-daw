#pragma once

#include <ms/core/Result.h>
#include <ms/model/Project.h>

#include <juce_audio_basics/juce_audio_basics.h>

#include <atomic>
#include <optional>
#include <string>
#include <vector>

namespace ms::app::analysis
{
    /** Offline measurements of the song for the co-producer (ADR-0048). Everything renders
        through a private player, so playback is untouched, and works on stereo float audio. */

    inline constexpr double sampleRate = 48000.0;
    inline constexpr double maxSeconds = 600.0;   ///< longer ranges are refused

    /** A stretch of rendered audio and where it sits in the song. */
    struct Clip
    {
        juce::AudioBuffer<float> audio;   ///< 2 channels
        double sampleRate = analysis::sampleRate;
        double fromBeat = 0.0, toBeat = 0.0;
    };

    /** Renders the mix (track empty) or one track as it sounds in the mix, others silent
        (a muted track renders silent). toBeat < 0 means the end of the song's content. */
    core::Result render (const model::Project&, std::optional<model::Id> track, double fromBeat, double toBeat,
                         Clip& out, const std::atomic<bool>* cancel = nullptr);

    struct Levels
    {
        float peakDbfs = -120.0f, rmsDbfs = -120.0f;   ///< sample peak, and RMS of both channels
        float integratedLufs = -70.0f, truePeakDbtp = -120.0f, loudnessRange = 0.0f;
        float crestDb = 0.0f;                           ///< peak to RMS
        double seconds = 0.0;
    };
    [[nodiscard]] Levels levels (const Clip&);

    struct Band
    {
        const char* name = "";
        double lowHz = 0.0, highHz = 0.0;
        float db = -120.0f;     ///< RMS level of the band
        float share = 0.0f;     ///< fraction of the total energy, 0..1
    };
    /** Six bands: sub, bass, low mids, mids, high mids, air. */
    [[nodiscard]] std::vector<Band> frequencyBalance (const Clip&);

    struct Stereo
    {
        float correlation = 1.0f;    ///< -1 (out of phase) .. 0 (unrelated) .. 1 (mono)
        float width = 0.0f;          ///< side energy / (mid + side), 0 = mono, 0.5 = very wide
        float balanceDb = 0.0f;      ///< right minus left level
        float monoLossDb = 0.0f;     ///< how much quieter the mono sum is than the stereo level
        bool silent = true;
    };
    [[nodiscard]] Stereo stereoImage (const Clip&);

    struct Transients
    {
        std::vector<double> seconds;   ///< onset times from the clip start
        float sensitivityDb = 9.0f;
    };
    /** Onsets: the 10 ms level jumps by sensitivityDb over the quietest of the last 30 ms
        and is above -50 dBFS; at least 60 ms apart. */
    [[nodiscard]] Transients transients (const Clip&, float sensitivityDb = 9.0f);

    struct Overlap
    {
        double lowHz = 0.0, highHz = 0.0;
        float aDb = -120.0f, bDb = -120.0f;   ///< RMS of each source in the band
        float overlap = 0.0f;                 ///< fraction of time both are loud and within 10 dB
    };
    struct Masking
    {
        std::vector<Overlap> bands;   ///< nine octave-wide bands, 20 Hz .. 16 kHz
        float score = 0.0f;           ///< 0 (no masking) .. 1, energy-weighted over the bands
    };
    /** How much two sources fight for the same bands at the same time. */
    [[nodiscard]] Masking masking (const Clip& a, const Clip& b);
}
