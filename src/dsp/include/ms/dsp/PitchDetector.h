#pragma once

#include <string>
#include <vector>

/** Monophonic YIN pitch detector (ADR-0135), shared by Mr Tuner (A1) and Mr AutoPitch (B1).
    Uses the exact YIN cumulative mean normalized difference function accelerated via
    ms::dsp::spectrum::fft() (O(N log N)) with parabolic peak refinement for sub-cent accuracy
    from A0 (27.5 Hz) to C7 (2093 Hz) across 44.1–192 kHz.
    Pure C++20, no JUCE. Preallocate via prepare() off the audio thread. */
namespace ms::dsp
{
    struct PitchReading
    {
        bool valid = false;             ///< false on silence or unvoiced / low-confidence input
        double frequencyHz = 0.0;       ///< detected fundamental frequency in Hz
        float confidence = 0.0f;        ///< 0..1 periodicity confidence (1 - min CMNDF)
        float rmsDb = -120.0f;          ///< frame RMS level in dBFS
        int midiNote = -1;              ///< nearest MIDI note (0..127), or -1 when !valid
        int octave = 0;                 ///< MIDI octave (A4 = 440 Hz -> octave 4)
        double cents = 0.0;             ///< signed offset from nearest equal-temperament note (-50..+50)
        std::string noteName;           ///< e.g. "A", "C#", "F" (empty when !valid)
    };

    /** Describes a detected frequency relative to an A4 reference (default 440 Hz). */
    [[nodiscard]] PitchReading describePitch (double frequencyHz, double refA4Hz = 440.0,
                                              float confidence = 1.0f, float rmsDb = -18.0f);

    class PitchDetector
    {
    public:
        /** Allocates work buffers for `sampleRate` (supports 22.05–192 kHz) down to `minFreqHz`
            (default 26.5 Hz for Mr Tuner; vocal detectors can pass 65 Hz for 2x lower CPU).
            Call off the audio thread. */
        void prepare (double sampleRate, double minFreqHz = 26.5);

        /** Required minimum input frame length in samples for accurate detection. */
        [[nodiscard]] int windowSize() const noexcept { return frameSize; }

        /** Allocation-free YIN estimation suitable for deterministic audio-thread tracking.
            Returns true when a periodic voiced fundamental was found above -54 dBFS. */
        [[nodiscard]] bool analyzeRaw (const float* samples, int numSamples,
                                       double& frequencyHzOut, float& confidenceOut, float& rmsDbOut) noexcept;

        /** Bounded allocation-free YIN estimation restricted to `[minHz, maxHz]` (used by
            Mr Vocal PitchTune's Voice Range control). */
        [[nodiscard]] bool analyzeRawBounded (const float* samples, int numSamples,
                                              double minHz, double maxHz,
                                              double& frequencyHzOut, float& confidenceOut, float& rmsDbOut) noexcept;

        /** Runs YIN pitch estimation on `numSamples` mono samples (oldest first; uses newest `windowSize()`
            samples if more are supplied). Returns an invalid PitchReading on silence (< -54 dBFS) or
            non-periodic input. */
        [[nodiscard]] PitchReading analyze (const float* samples, int numSamples,
                                            double refA4Hz = 440.0) noexcept;

    private:
        double sampleRate = 48000.0;
        int frameSize = 4096;           ///< analysis frame length (2 * integrationWindow)
        int halfWindow = 2048;          ///< W: YIN integration window & max lag
        int fftSize = 8192;             ///< power-of-two FFT size >= frameSize + halfWindow
        int minLag = 20;                ///< corresponds to ~2200 Hz
        int maxLag = 1800;              ///< corresponds to ~26.5 Hz

        std::vector<float> fftA;        ///< interleaved complex scratch (2 * fftSize)
        std::vector<float> fftB;        ///< interleaved complex scratch (2 * fftSize)
        std::vector<double> prefixSq;   ///< prefix sum of squared samples (frameSize + 1)
        std::vector<double> diff;       ///< YIN difference d(tau) (maxLag + 2)
        std::vector<double> cmndf;      ///< cumulative mean normalized difference d'(tau)
    };
}
