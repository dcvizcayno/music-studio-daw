#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Boss (ADR-0191): mid-frequency targeted saturator and harmonic sweetener with six tonal
    voicings (EDGY, CRUNCHY, BREAKY, SILKY, BASSY, DUSTY). Each voicing saturates its own mid band
    only (the lows and highs stay linear) and adds a type-specific tone shaper that fades in with
    DRIVE, so DRIVE = 0 is clean unity. Level-matched saturation staging, PDC-aligned parallel MIX,
    optional 4x polyphase oversampling (16 samples of latency, 0 at 1x), a ~15 Hz DC blocker, a clean
    OUT trim and a click-free 10 ms ACTIVE (I/O) true bypass. */
namespace ms::dsp::mrBoss
{
    inline constexpr int typeIndex         = 0;   ///< 0..5 EDGY|CRUNCHY|BREAKY|SILKY|BASSY|DUSTY (default 3 = SILKY)
    inline constexpr int driveIndex        = 1;   ///< 0..1 (0..100 %, default 0.30)
    inline constexpr int mixIndex          = 2;   ///< 0..1 (0..100 %, default 1.0), PDC-aligned parallel blend
    inline constexpr int outDbIndex        = 3;   ///< -15..+15 dB clean trim (default 0.0)
    inline constexpr int oversample4xIndex = 4;   ///< 0 = 1x (0 samples), 1 = 4x (16 samples) (default 1)
    inline constexpr int activeIndex       = 5;   ///< 0 = bypass, 1 = active (default 1), 10 ms click-free true bypass

    inline constexpr int paramCount = 6;
    inline constexpr int typeCount  = 6;

    inline constexpr int typeEdgy = 0, typeCrunchy = 1, typeBreaky = 2, typeSilky = 3, typeBassy = 4, typeDusty = 5;

    /** Lock-free snapshot written by the audio thread once per block (levels are linear amplitude,
        measured at the plug-in's own rate on the dry input and the final output). */
    struct Telemetry
    {
        float inputRms       = 0.0f;   ///< Linear RMS of the block input (max of L/R)
        float inputPeak      = 0.0f;   ///< Linear peak of the block input
        float outputRms      = 0.0f;   ///< Linear RMS of the block output
        float outputPeak     = 0.0f;   ///< Linear peak of the block output
        float driveActivity  = 0.0f;   ///< 0..1 how much harmonic/saturation content is being added right now (0 when bypassed or silent)
        int   type           = 3;      ///< Voicing the audio thread is using (0..5)
        bool  oversample4x   = true;   ///< Current oversampling mode
        bool  active         = true;   ///< False while the I/O bypass is (or is fading to) bypass
    };

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] Telemetry readTelemetry (const Effect&) noexcept;
}
