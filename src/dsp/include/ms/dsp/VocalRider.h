#pragma once

#include <ms/dsp/Effects.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

/** F01 - Mr Vocal Rider (ADR-0152, v5.1):
    Offline region & phrase vocal gain-riding analyzer + zero-latency real-time sidechain vocal rider.
    - Pure C++20, zero JUCE dependencies, real-time safe after prepare().
    - Supports solo voice, voice + instrumental bus (excluding lead), no backing bus, and silent reference.
    - Holds ride in pauses (zero upward ride in gaps), protects breaths, smooths selection edges,
      supports per-phrase acceptance and reversible trim into an editable automation curve,
      independent music sensitivity, post-rider output trim, Ride/Idle suspension, and lock-free
      history telemetry while preventing double application between Written Curve and Real-Time modes. */
namespace ms::dsp::vocalRider
{
    inline constexpr int rideGainIndex      = 0;  ///< Editable/automatable gain envelope: -12..+12 dB (default 0)
    inline constexpr int modeIndex          = 1;  ///< 0 = Written Curve (RT off), 1 = Real-Time Ride
    inline constexpr int targetIndex        = 2;  ///< Relative voice-to-music (or solo) target: -18..+12 dB (default 0)
    inline constexpr int maxUpIndex         = 3;  ///< Maximum upward ride: 0..12 dB (default 3 dB)
    inline constexpr int maxDownIndex       = 4;  ///< Maximum downward ride: 0..12 dB (default 3 dB)
    inline constexpr int sensitivityIndex   = 5;  ///< Vocal tracking sensitivity: 0..100 % (default 65 %)
    inline constexpr int smoothingIndex     = 6;  ///< Envelope smoothing time: 20..500 ms (default 140 ms)
    inline constexpr int pauseThreshIndex   = 7;  ///< Pause hold threshold: -60..-24 dBFS (default -42 dBFS)
    inline constexpr int breathProtectIndex = 8;  ///< Breath protection guard: 0 / 1 (default 1 = ON)
    inline constexpr int outputDbIndex      = 9;  ///< Post-rider output trim: -12..+12 dB (default 0 dB, never baked into ride lane)
    inline constexpr int musicSenseIndex    = 10; ///< Independent music/key sensitivity: 0..100 % (default 100 % = full tracking)

    enum class Mode : int
    {
        writtenCurve = 0,
        realTime     = 1
    };

    struct Settings
    {
        float targetDb         = 0.0f;    ///< relative voice-to-music target (or offset vs solo median), -18..+12 dB
        float maxUpDb          = 3.0f;    ///< max upward lift, 0..12 dB (starts at +3 dB)
        float maxDownDb        = 3.0f;    ///< max downward attenuation, 0..12 dB (starts at -3 dB)
        float sensitivity      = 0.65f;   ///< 0..1 vocal sensitivity
        float musicSensitivity = 1.0f;    ///< 0..1 backing/key influence (1.0 = full legacy tracking, 0.0 = solo anchor)
        float smoothingMs      = 140.0f;  ///< 20..500 ms
        float pauseThresholdDb = -42.0f;  ///< -60..-24 dBFS
        bool  breathProtect    = true;    ///< prevent upward boost on breaths / sibilant inhales
        float edgeFadeMs       = 60.0f;   ///< smooth cosine edge transition at selection / phrase edges
        double regionStartSec  = 0.0;     ///< start offset of analyzed region in seconds
    };

    struct Frame
    {
        double timeSec   = 0.0;
        float vocalDb    = -96.0f;
        float musicDb    = -96.0f;
        float gainDb     = 0.0f;
        bool isVoiced    = false;
        bool isBreath    = false;
        bool isPause     = true;
    };

    struct GainPoint
    {
        double timeSec = 0.0;
        float gainDb   = 0.0f;
    };

    struct Phrase
    {
        int id               = 0;
        double startSec      = 0.0;
        double endSec        = 0.0;
        bool accepted        = true;
        float trimDb         = 0.0f;   ///< reversible user vertical trim offset in dB (-12..+12, default 0)
        float avgVocalDb     = -96.0f;
        float avgMusicDb     = -96.0f;
        float avgRelDbBefore = 0.0f;
        float avgRelDbAfter  = 0.0f;
        float minGainDb      = 0.0f;
        float maxGainDb      = 0.0f;
    };

    struct AnalysisResult
    {
        bool valid                 = false;
        bool cancelled             = false;
        bool hasActiveBacking      = false;
        double sampleRate          = 48000.0;
        double regionStartSec      = 0.0;
        double regionEndSec        = 0.0;
        float soloAnchorDb         = -18.0f;
        float voicedRelDbBefore    = 0.0f;
        float voicedRelDbAfter     = 0.0f;
        float voicedSpreadBeforeDb = 0.0f; ///< P90 - P10 of voiced relative level before riding
        float voicedSpreadAfterDb  = 0.0f; ///< P90 - P10 of voiced relative level after riding
        float maxUpAppliedDb       = 0.0f;
        float maxDownAppliedDb     = 0.0f; ///< positive magnitude of maximum downward attenuation
        float gapMaxUpwardDb       = 0.0f; ///< max gain > 0 seen in pause/gap frames (expected ~0 dB)
        Settings settings;
        std::vector<Frame> frames;
        std::vector<Phrase> phrases;
    };

    /** Offline region analysis against an optional backing bus (musicL/musicR may be null or silent).
        `cancelFlag` may be null; if set true on another thread, analysis stops promptly with cancelled=true. */
    [[nodiscard]] AnalysisResult analyzeOffline (const float* vocalL, const float* vocalR, int numSamples,
                                                 const float* musicL, const float* musicR, int musicSamples,
                                                 double sampleRate, const Settings& settings,
                                                 const std::atomic<bool>* cancelFlag = nullptr);

    /** Builds a thinned, editable gain envelope (in seconds & dB) from an AnalysisResult,
        applying only phrases whose `accepted` flag (or optional override mask) is true and respecting
        reversible per-phrase `trimDb`, edge fades, breath protection, and maxUp/maxDown bounds.
        Outside accepted phrases and at exact selection boundaries, gain returns smoothly to 0.0 dB. */
    [[nodiscard]] std::vector<GainPoint> buildCurve (const AnalysisResult& result,
                                                     const std::vector<bool>* acceptedOverride = nullptr,
                                                     float thinToleranceDb = 0.08f);

    /** One-shot Auto Target estimate from an offline AnalysisResult.
        Measures median voiced difference (vocal - interpolated reference), excluding pauses and guarded breaths.
        Returns std::nullopt when no usable voiced frames exist. */
    [[nodiscard]] std::optional<float> estimateAutoTargetDb (const AnalysisResult& result,
                                                             float musicSensitivity01 = 1.0f);

    /** Linearly evaluates a sorted gain curve (dB) at `timeSec`. Returns 0.0 dB if empty. */
    [[nodiscard]] float evaluateCurveDb (const std::vector<GainPoint>& curve, double timeSec) noexcept;

    /** Applies a gain curve sample-accurately to stereo/mono audio into outL/outR (may alias vocalL/R). */
    void renderPreview (const float* vocalL, const float* vocalR,
                        float* outL, float* outR, int numSamples,
                        double sampleRate, double regionStartSec,
                        const std::vector<GainPoint>& curve) noexcept;

    /** Lock-free telemetry snapshot from a live Mr Vocal Rider effect instance. */
    struct Telemetry
    {
        float appliedGainDb = 0.0f;
        float outputTrimDb  = 0.0f;
        float vocalLevelDb  = -96.0f;
        float outputLevelDb = -96.0f;
        float vocalPeakDb   = -96.0f;
        float outputPeakDb  = -96.0f;
        float musicLevelDb  = -96.0f;
        float relativeDb    = 0.0f;
        bool holdingPause   = true;
        bool breathGuarded  = false;
        bool realTimeActive = false;
        bool hasSidechain   = false;
        bool musicActive    = false;
        bool monitorEnabled = true;
    };

    /** Timestamped ~20 ms lock-free history point for live graph rendering and reviewed Write capture. */
    struct HistoryPoint
    {
        double beat        = 0.0;
        double timeSec     = 0.0;
        float vocalDb      = -96.0f;
        float outputDb     = -96.0f;
        float gainDb       = 0.0f;
        float musicDb      = -96.0f;
        bool isPause       = true;
        bool isBreath      = false;
        bool playing       = false;
        bool discontinuity = false;
    };

    /** One-shot Auto Target estimate from live history points (uses -18 dBFS solo anchor or active key). */
    [[nodiscard]] std::optional<float> estimateAutoTargetDb (const std::vector<HistoryPoint>& history,
                                                             float pauseThreshDb,
                                                             float musicSensitivity01 = 1.0f,
                                                             bool useKey = true);

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
    void setMonitorEnabled (Effect&, bool enabled) noexcept;
    [[nodiscard]] bool isMonitorEnabled (const Effect&) noexcept;
    [[nodiscard]] size_t readHistory (const Effect&, HistoryPoint* dest, size_t maxCount, std::uint64_t& lastSeq) noexcept;
}
