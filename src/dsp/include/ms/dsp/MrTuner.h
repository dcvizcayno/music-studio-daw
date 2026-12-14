#pragma once

#include <ms/dsp/Effects.h>
#include <ms/dsp/PitchDetector.h>

#include <cstdint>
#include <memory>
#include <vector>

/** Mr Tuner (Pre-P2 Batch A1, ADR-0135): monophonic instrument tuner insert.
    - 0-sample latency; bit-transparent dry passthrough when unmuted; 5 ms click-free mute ramp.
    - Audio thread only pushes mono samples into a preallocated lock-free SPSC ring buffer
      (zero heap allocation, zero locks, zero FFT on the audio thread).
    - UI/worker thread pulls the latest frame via readInput() and runs PitchDetector::analyze(). */
namespace ms::dsp::mrTuner
{
    inline constexpr int refHzIndex = 0;   ///< A4 reference pitch 430..450 Hz (default 440.0 Hz)
    inline constexpr int muteIndex = 1;    ///< Mute output while tuning: 0 = Through, 1 = Muted (default 0)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();

    /** Copies the newest up to `count` mono samples (oldest first) from a running Mr Tuner into
        `dest`. Lock-free; returns how many samples were copied (0 for another effect). */
    int readInput (const Effect&, float* dest, int count) noexcept;

    /** Sample rate the Mr Tuner instance was last prepared with (or 48000 if not a Mr Tuner). */
    [[nodiscard]] double sampleRateOf (const Effect&) noexcept;

    /** Monotonically increasing count of audio samples written into the ring buffer, so the UI can
        detect stopped/silent streams and clear stale pitch readings cleanly. */
    [[nodiscard]] std::uint64_t samplesWritten (const Effect&) noexcept;
}
