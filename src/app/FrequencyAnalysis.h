#pragma once

#include "MixAnalysis.h"

#include <ms/model/Frequency.h>

#include <functional>

/** Clash finding for the Frequency view (ADR-0080): renders single mixer channels offline and
    measures where two of them are loud in the same octave at the same time. */
namespace ms::app::frequency
{
    inline constexpr double listenSeconds = 30.0;   ///< how much of the song is checked
    inline constexpr float reportFrom = 0.25f;      ///< smallest share of the time worth reporting
    inline constexpr int maxClashes = 5;

    /** Renders one mixer channel as it sounds in the mix (its buses and sends still play, every
        other channel is muted). */
    core::Result renderChannel (const model::Project&, int channel, double fromBeat, double toBeat,
                                analysis::Clip& out, const std::atomic<bool>* cancel = nullptr);

    /** The worst shared band of two rendered channels, or nullopt when nothing clashes enough. */
    [[nodiscard]] std::optional<model::frequency::Clash> worstBand (const analysis::Masking&, int a, int b);

    /** Clashes between `channel` and every other channel on the stage, over listenSeconds from
        `fromBeat` (from the start when that is past the end), worst first. `progress` gets
        0..1 and may be empty. */
    core::Result findClashes (const model::Project&, int channel, double fromBeat,
                              std::vector<model::frequency::Clash>& out, const std::atomic<bool>* cancel = nullptr,
                              const std::function<void (float)>& progress = {});
}
