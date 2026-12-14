#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Amp (Pre-P2 Batch C4, ADR-0144): 4x oversampled guitar amplifier & original built-in cabinet simulator.
    - Three voicings (Clean, Edge, Driven) using asymmetric multi-stage tube waveshaping with inter-stage
      DC blocking and optional 4x linear-phase oversampling (16-sample APDC via Oversampler4).
    - Interactive 3-band passive-inspired tone stack (Bass, Mid, Treble) + Presence.
    - Four original built-in minimum-phase speaker cabinet models (1x12 Open, 2x12 Tweed, 4x12 Vintage,
      4x12 Tight) with zero external downloads and click-free Cab Bypass for external IR loaders. */
namespace ms::dsp::mrAmp
{
    inline constexpr int modeIndex       = 0;   ///< Voicing: 0=Clean, 1=Edge, 2=Driven (default 1)
    inline constexpr int inputIndex      = 1;   ///< Input trim: -18.0 .. +18.0 dB (default 0.0 dB)
    inline constexpr int driveIndex      = 2;   ///< Preamp drive: 0.0 .. 1.0 (default 0.45)
    inline constexpr int bassIndex       = 3;   ///< Tone stack Bass: 0.0 .. 10.0 (default 5.0)
    inline constexpr int midIndex        = 4;   ///< Tone stack Mid: 0.0 .. 10.0 (default 5.0)
    inline constexpr int trebleIndex     = 5;   ///< Tone stack Treble: 0.0 .. 10.0 (default 5.0)
    inline constexpr int presenceIndex   = 6;   ///< Power-amp Presence: 0.0 .. 10.0 (default 5.0)
    inline constexpr int cabModelIndex   = 7;   ///< Cabinet: 0=1x12 Open, 1=2x12 Tweed, 2=4x12 Vintage, 3=4x12 Tight
    inline constexpr int cabBypassIndex  = 8;   ///< Cab bypass: 0=Cab On, 1=Cab Bypassed (amp stays active)
    inline constexpr int oversampleIndex = 9;   ///< 4x oversampling: 0=1x (0 smp), 1=4x (16 smp APDC, default 1)
    inline constexpr int outputIndex     = 10;  ///< Output trim: -24.0 .. +12.0 dB (default 0.0 dB)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
