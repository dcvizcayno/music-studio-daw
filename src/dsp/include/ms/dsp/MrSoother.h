#pragma once

#include <ms/dsp/Effects.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** Mr. Soother: adaptive resonance control. It finds frequencies that stand out against their surroundings,
    applies a moving cut only where and while they stick out, and lets the cut recover when the problem
    passes. Eight sensitivity bands steer the detector (they never equalize the program), Soft and Hard
    behaviour, frequency tilts of Detail and timing, L/R or M/S processing with Link and Focus, an external
    key, Delta / Key / Band listening, and a dedicated zero-latency tracking path.

    Parameter layout (80 automatable parameters, ids never renumber): 24 global parameters followed by
    8 band slots of 7 parameters each (b01_* .. b08_*).

    Latency: the spectral path reports exactly N samples (N = 1024 at <= 50 kHz, 2048 at <= 100 kHz, 4096
    above). The tracking path (lowLatency = 1) reports 0 samples. */
namespace ms::dsp::mrSoother
{
    inline constexpr int bandCount        = 8;
    inline constexpr int globalParamCount = 24;
    inline constexpr int paramsPerBand    = 7;
    inline constexpr int paramCount       = globalParamCount + bandCount * paramsPerBand;   // 80
    inline constexpr int spectrumPoints   = 128;   ///< log-spaced 20 Hz .. 20 kHz display points
    inline constexpr int historyPoints    = 180;   ///< 6 seconds of reduction history at 30 points per second

    // ---- Global parameter indexes ---------------------------------------------------------------
    inline constexpr int modeIndex          = 0;    ///< 0 Soft | 1 Hard (default 0)
    inline constexpr int depthIndex         = 1;    ///< 0..100 % (default 44). 0 is exactly zero reduction
    inline constexpr int detailIndex        = 2;    ///< 0..100 % (default 68)
    inline constexpr int attackMsIndex      = 3;    ///< 1..100 ms, log (default 9)
    inline constexpr int releaseMsIndex     = 4;    ///< 20..600 ms, log (default 105)
    inline constexpr int tiltDetailLoIndex  = 5;    ///< -40..40 percentage points (default -18)
    inline constexpr int tiltDetailHiIndex  = 6;    ///< -40..40 percentage points (default 20)
    inline constexpr int tiltAttackLoIndex  = 7;    ///< -2..2 octaves of time (default 0.5)
    inline constexpr int tiltAttackHiIndex  = 8;    ///< -2..2 octaves of time (default -0.5)
    inline constexpr int tiltReleaseLoIndex = 9;    ///< -2..2 octaves of time (default 0.4)
    inline constexpr int tiltReleaseHiIndex = 10;   ///< -2..2 octaves of time (default -0.4)
    inline constexpr int lowHzIndex         = 11;   ///< 20..20000 Hz, log (default 250). Detector window only
    inline constexpr int highHzIndex        = 12;   ///< 20..20000 Hz, log (default 15000)
    inline constexpr int stereoModeIndex    = 13;   ///< 0 L/R | 1 M/S (default 0)
    inline constexpr int linkIndex          = 14;   ///< 0..100 % (default 100)
    inline constexpr int focusIndex         = 15;   ///< -100..100 %: negative favours left/mid, positive right/side (default 0)
    inline constexpr int keyModeIndex       = 16;   ///< 0 Internal | 1 External (default 0)
    inline constexpr int maxCutDbIndex      = 17;   ///< 0 (Off) or 0.1..12 dB maximum attenuation (default 4)
    inline constexpr int wetTrimDbIndex     = 18;   ///< -12..12 dB, applied to wet only (default 0)
    inline constexpr int mixIndex           = 19;   ///< 0..100 % (default 92)
    inline constexpr int outDbIndex         = 20;   ///< -12..12 dB final output gain (default 0)
    inline constexpr int qualityIndex       = 21;   ///< 0 Normal | 1 High | 2 Ultra (default 0): hop N/4, N/8, N/16
    inline constexpr int phaseIndex         = 22;   ///< 0 Minimum | 1 Linear (default 0)
    inline constexpr int lowLatencyIndex    = 23;   ///< 0/1: dedicated zero-latency tracking path (default 0)

    // ---- Per-band parameter offsets (index = bandBase (b) + offset) ------------------------------
    [[nodiscard]] constexpr int bandBase (int band) noexcept { return globalParamCount + band * paramsPerBand; }
    inline constexpr int bEnabled = 0, bShape = 1, bFreq = 2, bSens = 3, bQ = 4, bSlope = 5, bFocus = 6;
    [[nodiscard]] constexpr int bandParam (int band, int offset) noexcept { return bandBase (band) + offset; }

    enum class Mode : int { soft = 0, hard = 1 };
    enum class StereoMode : int { leftRight = 0, midSide = 1 };
    enum class KeyMode : int { internal = 0, external = 1 };
    enum class Quality : int { normal = 0, high = 1, ultra = 2 };
    enum class Phase : int { minimum = 0, linear = 1 };
    enum class Shape : int { bell = 0, lowShelf, highShelf, lowCut, highCut, bandPass, bandReject, tilt };
    inline constexpr int shapeCount = 8, qualityCount = 3;

    /** Live audition (not a parameter, never saved, never active in offline export). */
    enum class AuditionMode : int { normal = 0, delta, keyListen, bandListen };

    enum class KeyStatus : int
    {
        internal = 0,         ///< keyMode is Internal
        missing,              ///< External requested but no distinct key signal: "Choose a key"
        connectedSilent,      ///< a key signal is connected but silent
        connectedActive       ///< a key signal is connected and active
    };

    inline constexpr float maxCutFloorDb = 0.1f, maxCutCeilingDb = 12.0f;

    // ---- Latency -----------------------------------------------------------------------------------
    /** Spectral frame length N at a sample rate: 1024 up to 50 kHz, 2048 up to 100 kHz, 4096 above. */
    [[nodiscard]] int frameSizeFor (double sampleRate) noexcept;
    /** Hop in samples for a quality (N/4, N/8, N/16). */
    [[nodiscard]] int hopFor (int frameSize, Quality) noexcept;
    /** Reported latency: N for the spectral path, 0 for the tracking path. */
    [[nodiscard]] int latencyFor (double sampleRate, bool lowLatency) noexcept;

    /** Lock-free snapshot written by the audio thread. Cut values are positive attenuation magnitudes in dB.
        Spectra are in dB relative to full scale (a full-scale sine reads 0 dB). The tracking path shows a
        coarser (24-cell) estimate that is interpolated to the 128 display points. */
    struct Telemetry
    {
        std::array<float, spectrumPoints> inputSpectrumDb0 {};   ///< input spectrum, channel 0 (left or mid)
        std::array<float, spectrumPoints> inputSpectrumDb1 {};   ///< input spectrum, channel 1 (right or side)
        std::array<float, spectrumPoints> cutDb0 {};             ///< effective cut after Mix (trims excluded), channel 0
        std::array<float, spectrumPoints> cutDb1 {};             ///< effective cut after Mix (trims excluded), channel 1
        std::array<float, spectrumPoints> sensitivityDb {};      ///< detector sensitivity curve (max of both channels)
        float deepestCutDb = 0.0f;                               ///< deepest cut right now, positive dB
        float vuDbL = -120.0f, vuDbR = -120.0f;                  ///< post-output RMS (300 ms), dBFS
        float peakDbL = -120.0f, peakDbR = -120.0f;              ///< post-output held peak, dBFS
        bool  clipL = false, clipR = false;                      ///< latched until resetClip()
        std::array<float, historyPoints> reductionHistoryDb {};  ///< oldest first, 6 s, positive dB
        KeyStatus keyStatus = KeyStatus::internal;
        int   latencySamples = 0;
        float latencyMs = 0.0f;
        Quality activeQuality = Quality::normal;
        Phase   activePhase = Phase::minimum;
        bool    activeLowLatency = false;
        AuditionMode activeAudition = AuditionMode::normal;
        bool  bypassed = false;
    };

    /** Persistent editor state (saveState / loadState). Printable ASCII, '|' separated, at most 64 KB. */
    struct UiState
    {
        bool qualityLock = false, lowLatencyLock = false;
        int  plotRangeDb = 12;        ///< 3, 6, 9, 12 or 18
        int  viewMode = 0;            ///< 0 Spectrum Desk, 1 Mastering Monitor
        bool presetDrawerOpen = false;
        int  selectedBand = -1;       ///< -1 none, 0..7
        int  savedQuality = 0;        ///< quality to restore when the tracking path is switched off
        int  savedPhase = 0;          ///< phase to restore when the tracking path is switched off
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
    /** Log-spaced frequency of display point i (20 Hz .. 20 kHz). */
    [[nodiscard]] double pointFrequency (int i, int points = spectrumPoints) noexcept;

    // ---- Audition and engine controls (lock-free, not parameters, never saved) --------------------------
    /** Cleared by reset(), prepare(), loadState() and bypass. Key Listen is refused unless a key is connected. */
    void setAuditionMode (Effect&, AuditionMode) noexcept;
    [[nodiscard]] AuditionMode auditionMode (const Effect&) noexcept;
    void setListenBand (Effect&, int band) noexcept;                 ///< 0..7, used by BandListen
    [[nodiscard]] int listenBand (const Effect&) noexcept;
    /** Bypass = aligned unity dry (latency is kept). Clears any audition. */
    void setBypass (Effect&, bool) noexcept;
    [[nodiscard]] bool isBypassed (const Effect&) noexcept;
    void resetClip (Effect&) noexcept;                               ///< clears the latched clip flags and peaks
    /** Test hook: freeze a bell shaped cut (freqHz, positive cutDb, width in octaves) so that phase and latency
        can be measured on a fixed gain target. cutDb <= 0 releases it. Not serialized. */
    void setFrozenCut (Effect&, double freqHz, double cutDb, double widthOctaves) noexcept;

    // ---- State ---------------------------------------------------------------------------------------------
    [[nodiscard]] UiState uiState (const Effect&);
    void setUiState (Effect&, const UiState&);
    [[nodiscard]] std::string encodeState (const UiState&);
    /** Returns false (and leaves `out` at defaults) when the text is not valid Mr. Soother state. */
    bool decodeState (std::string_view text, UiState& out);

    // ---- Analytical helpers (shared by the detector and by the editor curves) -------------------------------
    /** Detector sensitivity in dB at a frequency (all enabled bands combined, signed, before the window).
        channel 0 = left or mid, 1 = right or side (per-band focus relaxes the untargeted channel). */
    [[nodiscard]] double sensitivityDbAt (const Effect&, double freqHz, int channel = 0);
    /** One band's own sensitivity contribution in dB (0 when the band is disabled). */
    [[nodiscard]] double bandSensitivityDbAt (const Effect&, int band, double freqHz);
    /** Detector window weight 0..1 (lowHz .. highHz with tapered edges; endpoints are ordered and clamped). */
    [[nodiscard]] double windowWeightAt (const Effect&, double freqHz, double sampleRate = 48000.0);
    /** Detail in percent (0..100) at a frequency after the Detail tilt. */
    [[nodiscard]] double detailAt (const Effect&, double freqHz);
    /** Effective attack / release in ms at a frequency after the tilts and clamps (0.25..400, 5..2400). */
    [[nodiscard]] double attackMsAt (const Effect&, double freqHz);
    [[nodiscard]] double releaseMsAt (const Effect&, double freqHz);
    /** Linear gain applied to the wet signal for a cut in dB (positive cut -> gain <= 1). */
    [[nodiscard]] double cutDbToGain (double cutDb) noexcept;
}
