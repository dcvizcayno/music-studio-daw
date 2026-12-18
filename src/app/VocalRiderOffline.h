#pragma once

#include <ms/core/Result.h>
#include <ms/dsp/VocalRider.h>
#include <ms/engine/PluginPolicy.h>
#include <ms/model/Project.h>
#include <ms/model/VocalRiderModel.h>

#include <atomic>
#include <utility>
#include <vector>

/** Offline project-level Vocal Rider analysis helper (F01, ADR-0152).
    Renders the vocal channel (pre-rider, excluding master FX) and optional backing bus
    (strictly excluding the lead vocal channel) via Export::renderSong() in a private player,
    then runs ms::dsp::vocalRider::analyzeOffline() with full cooperative cancellation. */
namespace ms::app::vocalRiderOffline
{
    inline constexpr int backingNone            = -1; ///< Solo voice (no backing bus)
    inline constexpr int backingAutoInstrumental = -2; ///< All active channels excluding the lead vocal channel

    struct AnalyzeRequest
    {
        int vocalChannel              = 1;
        model::Id riderEffectId       = model::invalidId; ///< Bypassed during pre-rider vocal render
        int backingBus                = backingAutoInstrumental;
        double fromBeat               = 0.0;
        double toBeat                 = 16.0;
        double sampleRate             = 48000.0;
        dsp::vocalRider::Settings settings;
        engine::PluginLoadPolicy pluginPolicy;
    };

    struct AnalyzeOutcome
    {
        core::Result status = core::Result::success();
        dsp::vocalRider::AnalysisResult analysis;
        double fromBeat = 0.0;
        double toBeat   = 0.0;
    };

    [[nodiscard]] AnalyzeOutcome analyzeProject (const model::Project& project,
                                                 const AnalyzeRequest& request,
                                                 const std::atomic<bool>* cancel = nullptr);

    /** Converts a time-indexed curve (seconds + dB) into beat-indexed points using the project's tempo map. */
    [[nodiscard]] std::vector<std::pair<double, float>> curveToBeatPairs (
        const model::Project& project,
        const std::vector<dsp::vocalRider::GainPoint>& curve);

    /** Converts a time-indexed curve into AutomationPoint list suitable for ProjectPlayer::VocalRiderPreview. */
    [[nodiscard]] std::vector<model::AutomationPoint> curveToAutomationPoints (
        const model::Project& project,
        const std::vector<dsp::vocalRider::GainPoint>& curve);

    /** Converts accepted phrases in an AnalysisResult into beat-indexed PhraseSpans for model::vocalRider::commitRiderCurve. */
    [[nodiscard]] std::vector<model::vocalRider::PhraseSpan> acceptedPhraseSpansBeats (
        const model::Project& project,
        const dsp::vocalRider::AnalysisResult& analysis,
        const std::vector<bool>* acceptedOverride = nullptr);

    /** Converts a captured real-time ride pass (from playback telemetry history) into a reviewable
        AnalysisResult draft with detected phrases, honoring explicit beat ranges across seeks/loops.
        Never mutates project automation; the user reviews, trims/accepts phrases, and clicks Apply. */
    [[nodiscard]] AnalyzeOutcome buildCapturedDraft (
        const model::Project& project,
        const std::vector<dsp::vocalRider::HistoryPoint>& capturedPoints,
        const dsp::vocalRider::Settings& settings,
        double sampleRate = 48000.0);
}
