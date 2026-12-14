#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr PoorMan Tec (Pre-P2 Batch D2, ADR-0146): Passive Program Equalizer.
    Honors every requirement of Mr-PoorMan-Tec-Design-and-Planning-Prompt.md:
      - Zero oversampling anywhere (0 samples latency, runs natively at session sample rate).
      - Exactly 8 controls (LF Boost, LF Atten, LF Freq 20/30/40/60/70/100 Hz, HF Boost, HF Atten,
        shared HF Freq 3/4/5/8/10/12/16 kHz, TP Drive CAL..+12 dB, Output -24..+12 dB) + single host Bypass.
      - Distinct LF boost & attenuation shelf contours so simultaneous boost + cut yields deep bass lift
        with an adjacent upper-bass dip (zero cancellation).
      - Dual-path 10 ms crossfade on stepped LF/HF selector switches (click-free automation).
      - Nominal -20 dB passive loss cleanly recovered (+20 dB) by a smooth base-rate line amplifier
        calibrated to unity at CAL and zero EQ settings. */
namespace ms::dsp::mrPoorManTec
{
    inline constexpr int lfBoostIndex = 0;   ///< LF Boost dial: 0.0 .. 10.0 (default 0.0)
    inline constexpr int lfAttenIndex = 1;   ///< LF Atten dial: 0.0 .. 10.0 (default 0.0)
    inline constexpr int lfHzIndex    = 2;   ///< LF Selector: 0=20, 1=30, 2=40, 3=60, 4=70, 5=100 Hz (default 3 = 60 Hz)
    inline constexpr int hfBoostIndex = 3;   ///< HF Boost dial: 0.0 .. 10.0 (default 0.0)
    inline constexpr int hfAttenIndex = 4;   ///< HF Atten dial: 0.0 .. 10.0 (default 0.0)
    inline constexpr int hfKHzIndex   = 5;   ///< Shared HF Selector: 0=3, 1=4, 2=5, 3=8, 4=10, 5=12, 6=16 kHz (default 4 = 10 kHz)
    inline constexpr int tpDriveIndex = 6;   ///< TP Drive above CAL: 0.0 (CAL) .. +12.0 dB (default 0.0)
    inline constexpr int outputIndex  = 7;   ///< Clean post-amp Output trim: -24.0 .. +12.0 dB (default 0.0 dB)

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
    [[nodiscard]] double lfChoiceHz (int index) noexcept;
    [[nodiscard]] double hfChoiceHz (int index) noexcept;
}
