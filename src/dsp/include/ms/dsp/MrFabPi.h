#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Mr. Fab-pi: 24-band mastering and mixing equalizer with dynamic EQ, spectral dynamics, three
    processing modes (zero latency, natural phase, linear phase), clean/subtle/warm character,
    per-band placement (stereo, left, right, mid, side and immersive speaker groups up to 9.1.6),
    a pre/post/side-chain analyzer, EQ match, an instance registry and an intelligent band solo.

    Parameter layout (454 automatable parameters, ids never renumber): 22 global parameters followed
    by 24 bands of 18 parameters each (b01_* .. b24_*). */
namespace ms::dsp::mrFabPi
{
    inline constexpr int bandCount        = 24;
    inline constexpr int globalParamCount = 22;
    inline constexpr int paramsPerBand    = 18;
    inline constexpr int paramCount       = globalParamCount + bandCount * paramsPerBand;   // 454
    inline constexpr int spectrumPoints   = 128;   ///< log-spaced 20 Hz .. 20 kHz analyzer points

    // ---- Global parameter indexes ---------------------------------------------------------------
    inline constexpr int processingModeIndex = 0;    ///< 0 Zero Latency | 1 Natural Phase | 2 Linear Phase (default 1)
    inline constexpr int linearResolutionIndex = 1;  ///< 0 Low | 1 Medium | 2 High | 3 Very High | 4 Maximum (default 1)
    inline constexpr int characterModeIndex = 2;     ///< 0 Clean | 1 Subtle | 2 Warm (default 0)
    inline constexpr int outputGainDbIndex = 3;      ///< -96..+36 dB, <= -95.5 is silence (default 0)
    inline constexpr int outputPanIndex = 4;         ///< -1..+1 (default 0)
    inline constexpr int outputPanModeIndex = 5;     ///< 0 L/R | 1 M/S (default 0)
    inline constexpr int gainScaleIndex = 6;         ///< 0..2 (default 1 = 100 %)
    inline constexpr int autoGainIndex = 7;          ///< 0/1 (default 0)
    inline constexpr int phaseInvertIndex = 8;       ///< 0/1 (default 0)
    inline constexpr int activeIndex = 9;            ///< 0 Bypass | 1 Active (default 1), 10 ms click-free, PDC aligned
    inline constexpr int displayRangeIndex = 10;     ///< 0 +/-3 | 1 +/-6 | 2 +/-12 | 3 +/-30 dB (default 2)
    inline constexpr int gainQInteractionIndex = 11; ///< 0/1 (default 0)
    inline constexpr int soloBandIndex = 12;         ///< -1 off, 0..23 band index (default -1)
    inline constexpr int soloLevelDbIndex = 13;      ///< -24..+12 dB (default 0)
    inline constexpr int analyzerPreIndex = 14;      ///< 0/1 (default 1)
    inline constexpr int analyzerPostIndex = 15;     ///< 0/1 (default 1)
    inline constexpr int analyzerScIndex = 16;       ///< 0/1 (default 0)
    inline constexpr int analyzerResIndex = 17;      ///< 0 1024 | 1 2048 | 2 4096 | 3 8192 (default 2)
    inline constexpr int analyzerTiltIndex = 18;     ///< 0..9 dB/oct (default 4.5)
    inline constexpr int analyzerFreezeIndex = 19;   ///< 0/1 (default 0)
    inline constexpr int pianoVisibleIndex = 20;     ///< 0/1 (default 0)
    inline constexpr int channelLayoutIndex = 21;    ///< 0 Stereo | 1 Mono | 2 5.1 | 3 7.1.4 | 4 9.1.6 (default 0)

    // ---- Per-band parameter offsets (index = bandBase (b) + offset) ------------------------------
    [[nodiscard]] constexpr int bandBase (int band) noexcept { return globalParamCount + band * paramsPerBand; }
    inline constexpr int bEnabled = 0, bShape = 1, bFreq = 2, bGain = 3, bQ = 4, bSlope = 5, bPlace = 6,
                         bDynRange = 7, bDynThresh = 8, bDynAttack = 9, bDynRelease = 10, bDynTrigger = 11,
                         bDynScLow = 12, bDynScHigh = 13, bDynExtSc = 14, bSpectral = 15, bSpecDensity = 16, bSpecTilt = 17;
    [[nodiscard]] constexpr int bandParam (int band, int offset) noexcept { return bandBase (band) + offset; }

    enum class Mode : int { zeroLatency = 0, naturalPhase = 1, linearPhase = 2 };
    enum class Shape : int { bell = 0, lowShelf, lowCut, highShelf, highCut, notch, bandPass, tiltShelf, flatTilt, allPass };
    enum class Place : int { stereo = 0, left, right, mid, side, all, center, lr, lssRss, lsrRsr, lfe, heights };
    enum class Enabled : int { off = 0, active = 1, bypassed = 2 };
    enum class Layout : int { stereo = 0, mono, surround51, immersive714, immersive916 };

    inline constexpr int shapeCount = 10, placeCount = 12, resolutionCount = 5;
    inline constexpr float brickwallSlope = 96.5f;       ///< bNN_slope >= this is the brickwall (LP/HP only)
    inline constexpr float minOutputDb = -96.0f, maxOutputDb = 36.0f;
    inline constexpr float silenceOutputDb = -95.5f;     ///< <= this the output is silent (-inf)

    /** Spectral dynamics (STFT) latency in samples, added whenever an active band has spectral == 1. */
    inline constexpr int spectralLatencySamples = 2048;
    inline constexpr int naturalPhaseLatencySamples = 16;

    /** Linear phase latency in samples at 44.1 kHz per resolution: 3072, 5120, 9216, 17408, 66560. */
    [[nodiscard]] int linearPhaseLatencyAt441 (int resolution) noexcept;
    /** The same, scaled proportionally to the sample rate (never below the FIR's own delay). */
    [[nodiscard]] int linearPhaseLatency (int resolution, double sampleRate) noexcept;

    /** Lock-free snapshot written by the audio thread (levels linear, spectra in dB relative to full scale
        with the analyzer tilt applied). */
    struct Telemetry
    {
        float peakL = 0.0f, peakR = 0.0f, rmsL = 0.0f, rmsR = 0.0f;
        std::array<float, spectrumPoints> preSpectrumDb {};    ///< input spectrum (-120 when off)
        std::array<float, spectrumPoints> postSpectrumDb {};   ///< output spectrum
        std::array<float, spectrumPoints> scSpectrumDb {};     ///< side-chain spectrum
        std::array<float, bandCount> bandDynGainDb {};         ///< dynamic/spectral gain each band moves now (dB, 0 at rest)
        int  latencySamples = 0;
        bool dynDisabledByResolution = false;   ///< linear phase at Very High / Maximum: dynamic and spectral bands rest
        bool active = true;
        bool spectralActive = false;
        float autoGainDb = 0.0f;                ///< makeup the Auto Gain adds right now
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    /** An instance that is not listed by instances() (a UI model that only evaluates curves). */
    [[nodiscard]] std::unique_ptr<Effect> createDetached();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;

    /** Log-spaced frequency of analyzer point i (20 Hz .. 20 kHz). */
    [[nodiscard]] double pointFrequency (int i, int points = spectrumPoints) noexcept;

    // ---- Analytical helpers (used by the UI curve and by the DSP tests) --------------------------

    /** Magnitude in dB of the EQ curve at the dynamic bands' resting position (gain scale applied,
        output gain excluded). Zero Latency designs at sampleRate with the near-Nyquist cramping
        compensation; Natural and Linear Phase use the analog-matched design (4x rate).
        placementFilter < 0 sums every enabled band; >= 0 only the bands whose placement equals it. */
    [[nodiscard]] double evaluateMagnitudeDb (const Effect&, double freqHz, double sampleRate, int placementFilter = -1);
    /** The curve at many frequencies at once (designs every band once): outDb[i] for freqsHz[i]. */
    void computeCurveDb (const Effect&, const double* freqsHz, int count, double sampleRate, double* outDb, int placementFilter = -1);
    /** One band's own magnitude in dB (0 when the band is off or bypassed). */
    [[nodiscard]] double evaluateBandMagnitudeDb (const Effect&, int band, double freqHz, double sampleRate);
    /** Auto Gain makeup in dB: minus the average of the curve over 50 Hz .. 10 kHz (0 when Auto Gain is off). */
    [[nodiscard]] double autoGainMakeupDb (const Effect&, double sampleRate);
    /** The slope (dB/oct) a band actually uses after the shape's minimum is enforced (Bell/Notch 12, shelves/tilt 6). */
    [[nodiscard]] float effectiveSlope (Shape, float slope) noexcept;

    /** Frequency text such as "100", "1k", "2.5k", "440hz", "A4" (440 Hz), "C4" (261.63 Hz), "C#3+13" or
        "D#5 -5" (cents after the note). Returns nullopt for anything that is not a frequency. */
    [[nodiscard]] std::optional<double> parseFrequencyText (std::string_view text);
    /** Name of the nearest note ("A4", "C#3") and its cents offset, for the piano display. */
    [[nodiscard]] std::string noteNameForFrequency (double hz, int* centsOut = nullptr);
    [[nodiscard]] double noteFrequency (int midiNote) noexcept;

    // ---- EQ Match ---------------------------------------------------------------------------------
    struct MatchBand
    {
        Shape shape = Shape::bell;
        double freqHz = 1000.0;
        double gainDb = 0.0;
        double q = 1.0;
    };
    /** Fits up to maxBands Bell/Shelf bands to (ref - input). The spectra are in dB on `numBins` linearly
        spaced bins from 0 Hz to sampleRate / 2 (bin k sits at k * sampleRate / (2 * (numBins - 1))). */
    [[nodiscard]] std::vector<MatchBand> computeEqMatchBands (const float* inputSpecDb, const float* refSpecDb,
                                                              int numBins, double sampleRate, int maxBands);
    /** The same for the analyzer's log-spaced telemetry points (20 Hz .. 20 kHz). */
    [[nodiscard]] std::vector<MatchBand> computeEqMatchBandsLog (const float* inputSpecDb, const float* refSpecDb,
                                                                 int numPoints, int maxBands);
    /** Writes the match bands into free bands of `fx` (first free slots), returns how many were written. */
    int applyMatchBands (Effect& fx, const std::vector<MatchBand>& bands);

    // ---- Multichannel -------------------------------------------------------------------------------
    /** Processes 1 (mono), 2 (stereo), 6 (5.1), 12 (7.1.4) or 16 (9.1.6) channels in place with the plug-in's
        bands, mapping each band's placement onto speaker groups. Always time-domain (no linear phase). */
    void processMultichannel (Effect&, float* const* channels, int numChannels, int numSamples,
                              const float* const* sidechain = nullptr, int numSidechain = 0);
    /** Whether `placement` acts on `channel` of the layout implied by numChannels (1, 2, 6, 12, 16). */
    [[nodiscard]] bool placementTouchesChannel (int placement, int channel, int numChannels) noexcept;

    // ---- State: EQ Match reference spectrum and MIDI Learn mappings ---------------------------------
    void setReferenceSpectrum (Effect&, const float* db, int count);
    [[nodiscard]] bool getReferenceSpectrum (const Effect&, float* dbOut, int count);   ///< false when none saved
    void setMidiLearnState (Effect&, const std::string&);
    [[nodiscard]] std::string midiLearnState (const Effect&);
    void setInstanceLabel (Effect&, const std::string&);
    /** The text saveState() writes for a saved reference spectrum (128 dB values, or none) and MIDI Learn mappings. */
    [[nodiscard]] std::string encodeState (const float* referenceDb128, const std::string& midiLearn);
    /** The inverse; returns false when the text is not Mr. Fab-pi state. hasReference tells whether the spectrum was filled. */
    bool decodeState (std::string_view text, float* referenceDb128, bool& hasReference, std::string& midiLearn);

    // ---- Instance registry (thread safe) ---------------------------------------------------------------
    struct InstanceInfo
    {
        std::uint64_t id = 0;
        std::string label;
        bool active = true;
        int bandsInUse = 0;
        std::array<float, spectrumPoints> curveDb {};    ///< EQ curve at the 128 analyzer frequencies
        std::array<float, spectrumPoints> postSpectrumDb {};
    };
    [[nodiscard]] std::vector<InstanceInfo> instances();
    [[nodiscard]] std::uint64_t instanceId (const Effect&);
    /** Collision: 0..1 per point, high where both spectra are loud (above floor) and within 6 dB of each other. */
    void computeCollisions (const float* a, const float* b, int points, float* out01) noexcept;
}
