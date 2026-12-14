#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Solid-EQ (Pre-P2 Batch D3, ADR-0147): 4-band +-15 dB console-inspired channel EQ.
    - Selectable Brown (musical broad proportional-Q) and Black (tight surgical proportional-Q) curves.
    - 18 dB/oct HPF (20 Off..350 Hz) and 12 dB/oct LPF (3..20 kHz Off).
    - LF & HF bands switchable between Shelf and Bell; LMF & HMF fully parametric with variable Q.
    - Gain-compensated analog console Input Drive (0..+18 dB) and Output trim (-18..+18 dB).
    - Selectable 1x (0 smp) / 4x Oversampling (16 smp APDC via Oversampler4, toggled by the Mr logo)
      that eliminates Nyquist HF cramping and drive fold-back aliasing cleanly. */
namespace ms::dsp::mrSolidEq
{
    inline constexpr int modeIndex       = 0;   ///< 0 = Brown (musical), 1 = Black (surgical) (default 0)
    inline constexpr int hpfIndex        = 1;   ///< 18 dB/oct HPF: 20 (Off) .. 350 Hz (default 20)
    inline constexpr int lpfIndex        = 2;   ///< 12 dB/oct LPF: 3000 .. 20000 (Off) Hz (default 20000)
    inline constexpr int lfGainIndex     = 3;   ///< LF Gain: -15 .. +15 dB (default 0)
    inline constexpr int lfFreqIndex     = 4;   ///< LF Freq: 30 .. 450 Hz (default 80)
    inline constexpr int lfBellIndex     = 5;   ///< LF Bell toggle: 0 = Shelf, 1 = Bell (default 0)
    inline constexpr int lmfGainIndex    = 6;   ///< LMF Gain: -15 .. +15 dB (default 0)
    inline constexpr int lmfFreqIndex    = 7;   ///< LMF Freq: 200 .. 2500 Hz (default 500)
    inline constexpr int lmfQIndex       = 8;   ///< LMF Q: 0.4 .. 4.0 (default 1.2)
    inline constexpr int hmfGainIndex    = 9;   ///< HMF Gain: -15 .. +15 dB (default 0)
    inline constexpr int hmfFreqIndex    = 10;  ///< HMF Freq: 600 .. 7000 Hz (default 2500)
    inline constexpr int hmfQIndex       = 11;  ///< HMF Q: 0.4 .. 4.0 (default 1.2)
    inline constexpr int hfGainIndex     = 12;  ///< HF Gain: -15 .. +15 dB (default 0)
    inline constexpr int hfFreqIndex     = 13;  ///< HF Freq: 1500 .. 16000 Hz (default 10000)
    inline constexpr int hfBellIndex     = 14;  ///< HF Bell toggle: 0 = Shelf, 1 = Bell (default 0)
    inline constexpr int driveIndex      = 15;  ///< Gain-compensated console Drive: 0 .. 18 dB (default 0)
    inline constexpr int outputIndex     = 16;  ///< Output trim: -18 .. +18 dB (default 0)
    inline constexpr int oversampleIndex = 17;  ///< Mr logo 1x/4x OS toggle: 0 = 1x (0 smp), 1 = 4x (16 smp, default 0)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
