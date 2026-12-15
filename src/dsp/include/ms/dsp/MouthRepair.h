#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

/** F05 · Mouth Click and Plosive Repair (ADR-0156).
    Pure C++20 offline Audio Editor detector & localized repair engine:
    - Marks suspected mouth clicks and low-frequency P/B plosives separately.
    - Preserves breaths, 'T' bursts, and guitar/musical pick attacks by default.
    - Supports per-event review (accept / skip / reject), single-event apply, or
      batch apply of reviewed accepted events (1 Undo step via Studio).
    - Mouth clicks: smooth derivative-matched Hermite/AR waveform interpolation strictly
      across the short isolated impulse (<= 6.5 ms).
    - Plosives: localized zero-phase high-pass attenuation strictly around the wind burst,
      leaving surrounding audio and rejected events bit-for-bit untouched. */
namespace ms::dsp::mouthRepair
{
    enum class EventKind
    {
        mouthClick = 0, ///< Short isolated mouth click / lip smack impulse
        plosive    = 1  ///< Localized low-frequency wind burst (P / B plosive)
    };

    struct Event
    {
        std::uint64_t id    = 0;
        EventKind kind      = EventKind::mouthClick;
        int startSample     = 0;
        int endSample       = 0;     ///< Exclusive
        int peakSample      = 0;
        float confidence    = 0.0f;  ///< 0..1
        float peakMetricDb  = 0.0f;  ///< Diagnostic crest or LF-to-mid ratio (dB)
        bool accepted       = true;  ///< False when skipped/rejected by user review
        bool operator== (const Event&) const = default;
    };

    struct DetectOptions
    {
        int fromSample          = 0;
        int toSample            = 0;      ///< 0 = entire buffer
        bool detectClicks       = true;
        bool detectPlosives     = true;
        float clickSensitivity  = 0.55f;  ///< 0..1 (higher = lower threshold)
        float plosiveSensitivity = 0.55f; ///< 0..1 (higher = lower threshold)
    };

    struct ApplyRequest
    {
        std::vector<Event> events;        ///< Only events with accepted == true are repaired
        float plosiveReduction  = 0.85f;  ///< 0..1 attenuation of localized sub-140 Hz wind burst
        float plosiveCutoffHz   = 140.0f; ///< Localized zero-phase HPF cutoff for plosives (80..220 Hz)
        bool removedOnly        = false;  ///< True = output exact removed signal (dry - processed)
    };

    struct ApplyReport
    {
        bool ok              = false;
        bool cancelled       = false;
        std::string error;
        int clicksRepaired   = 0;
        int plosivesRepaired = 0;
        int eventsSkipped    = 0;
        float peakDelta      = 0.0f;
    };

    /** Detects and separately labels suspected mouth clicks and P/B plosives in `[fromSample, toSample)`.
        Sorted chronologically by `startSample`. */
    [[nodiscard]] std::vector<Event> detect (const std::vector<const float*>& channels,
                                             int numSamples,
                                             double sampleRate,
                                             const DetectOptions& opts = {},
                                             const std::atomic<bool>* cancel = nullptr);

    /** Repairs only events marked `accepted == true`, leaving rejected events and all samples
        outside repaired event windows bit-for-bit identical to input (or exact `dry - processed`
        when `removedOnly == true`). */
    [[nodiscard]] ApplyReport apply (const std::vector<const float*>& inChannels,
                                     const std::vector<float*>& outChannels,
                                     int numSamples,
                                     double sampleRate,
                                     const ApplyRequest& req,
                                     const std::atomic<bool>* cancel = nullptr);
}
