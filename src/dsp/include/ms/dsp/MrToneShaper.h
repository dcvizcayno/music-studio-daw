#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Tone Shaper (Pre-P2 Batch D1, ADR-0145): minimalist 0-sample linear passive tone shaper.
    - Purely linear passive-style Tone (broad asymmetric high shelf) and Body (low-mid weight/cleanup
      contour) with nominal 20 dB passive attenuation cleanly recovered to exact unity at neutral.
    - Strictly zero harmonic coloration (distinct from Mr Tone EQ's transformer drive).
    - Smooth parameter gliding (zero zipper noise) and bit-transparent unity when Tone = 0, Body = 0,
      Output = 0 dB. */
namespace ms::dsp::mrToneShaper
{
    inline constexpr int toneIndex   = 0;   ///< Broad asymmetric passive high shelf: -10.0 .. +10.0 (default 0.0)
    inline constexpr int bodyIndex   = 1;   ///< Low-mid / mid passive contour: -10.0 .. +10.0 (default 0.0)
    inline constexpr int outputIndex = 2;   ///< Clean linear output trim: -18.0 .. +18.0 dB (default 0.0 dB)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
