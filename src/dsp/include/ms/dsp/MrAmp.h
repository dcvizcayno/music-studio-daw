#pragma once

#include <ms/dsp/Effects.h>

#include <memory>
#include <vector>

/** Mr Amp (Pre-P2 Batch C4, ADR-0144; extended with F07 Cabinet IR A/B, ADR-0159):
    4x oversampled guitar amplifier with original built-in cabinet simulator and User Cabinet IR A/B.
    - Three voicings (Clean, Edge, Driven) using asymmetric multi-stage tube waveshaping with inter-stage
      DC blocking and optional 4x linear-phase oversampling (16-sample APDC via Oversampler4).
    - Interactive 3-band passive-inspired tone stack (Bass, Mid, Treble) + Presence.
    - Four original built-in minimum-phase speaker cabinet models (1x12 Open, 2x12 Tweed, 4x12 Vintage,
      4x12 Tight) plus optional User IR A/B mode (two WAV IR slots, off-audio-thread resampling &
      cross-correlation alignment, zero-latency partitioned FFT convolution, A/B blend, output trim,
      automatic built-in cab bypass to prevent double cabinet processing, and click-free Cab Bypass). */
namespace ms::dsp::mrAmp
{
    inline constexpr int modeIndex       = 0;   ///< Voicing: 0=Clean, 1=Edge, 2=Driven (default 1)
    inline constexpr int inputIndex      = 1;   ///< Input trim: -18.0 .. +18.0 dB (default 0.0 dB)
    inline constexpr int driveIndex      = 2;   ///< Preamp drive: 0.0 .. 1.0 (default 0.45)
    inline constexpr int bassIndex       = 3;   ///< Tone stack Bass: 0.0 .. 10.0 (default 5.0)
    inline constexpr int midIndex        = 4;   ///< Tone stack Mid: 0.0 .. 10.0 (default 5.0)
    inline constexpr int trebleIndex     = 5;   ///< Tone stack Treble: 0.0 .. 10.0 (default 5.0)
    inline constexpr int presenceIndex   = 6;   ///< Power-amp Presence: 0.0 .. 10.0 (default 5.0)
    inline constexpr int cabModelIndex   = 7;   ///< Built-in cabinet: 0=1x12 Open, 1=2x12 Tweed, 2=4x12 Vintage, 3=4x12 Tight
    inline constexpr int cabBypassIndex  = 8;   ///< Cab bypass: 0=Cab On, 1=Cab Bypassed (amp stays active)
    inline constexpr int oversampleIndex = 9;   ///< 4x oversampling: 0=1x (0 smp), 1=4x (16 smp APDC, default 1)
    inline constexpr int outputIndex     = 10;  ///< Output trim: -24.0 .. +12.0 dB (default 0.0 dB)
    // F07 · Cabinet IR A/B (ADR-0159): appended after legacy indices so existing songs/presets remain intact.
    inline constexpr int cabModeIndex    = 11;  ///< 0=Built-in (default), 1=User IR A/B (auto-bypasses built-in cab)
    inline constexpr int irBlendIndex    = 12;  ///< User IR A/B blend: 0.0 (100% A) .. 1.0 (100% B), default 0.5
    inline constexpr int irAlignIndex    = 13;  ///< User IR auto time alignment: 0=Off, 1=Auto (default 1)
    inline constexpr int irTrimIndex     = 14;  ///< User IR cabinet output trim: -18.0 .. +18.0 dB (default 0.0 dB)

    inline constexpr int maxIrSamples = 4096;   ///< ~85 ms @ 48 kHz (covers full cabinet IRs at 0 added latency)
    inline constexpr int irPartSize   = 256;
    inline constexpr int irFftSize    = 512;
    inline constexpr int irMaxParts   = maxIrSamples / irPartSize;

    /** Raw loaded WAV impulse response passed from the app/engine layer off the audio thread. */
    struct RawIr
    {
        std::vector<float> left;
        std::vector<float> right;
        double sampleRate = 48000.0;

        [[nodiscard]] bool empty() const noexcept { return left.empty() && right.empty(); }
    };

    /** Pre-resampled, optionally phase/time-aligned, partitioned-FFT IR bank prepared off the audio thread. */
    struct PreparedIrBank;

    struct IrBankInfo
    {
        bool hasA = false;
        bool hasB = false;
        int lengthA = 0;
        int lengthB = 0;
        int alignmentShiftSamples = 0;   ///< lag applied to B to align to A when autoAlign is on
        double sampleRate = 48000.0;
    };

    /** Resamples `slotA` and `slotB` to `targetSampleRate`, optionally aligns B to A by cross-correlation,
        and precomputes all zero-latency FFT partitions. Strictly call OFF the audio thread. */
    [[nodiscard]] std::shared_ptr<const PreparedIrBank> prepareUserIrPair (const RawIr& slotA,
                                                                           const RawIr& slotB,
                                                                           double targetSampleRate,
                                                                           bool autoAlign = true);

    /** Returns metadata (presence, lengths, alignment shift) for a prepared bank. */
    [[nodiscard]] IrBankInfo bankInfo (const PreparedIrBank*) noexcept;

    /** Publishes a prepared IR bank atomically into a Mr Amp Effect instance (lock-free audio-thread read). */
    void setUserIrBank (Effect&, std::shared_ptr<const PreparedIrBank>);

    /** Reads the currently installed IR bank metadata from a Mr Amp Effect instance (UI/tests). */
    [[nodiscard]] IrBankInfo installedBankInfo (const Effect&) noexcept;

    [[nodiscard]] const std::vector<ParamSpec>& specs();
    [[nodiscard]] std::unique_ptr<Effect> create();
}
