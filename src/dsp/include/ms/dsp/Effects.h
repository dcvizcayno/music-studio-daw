#pragma once

#include "InsertTap.h"

#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ms::dsp
{
    /** The built-in effects. The string ids (toString) are stored in song files: never rename one. */
    enum class EffectType { eq, compressor, gate, limiter, reverb, delay, chorus, saturator, filter, phaser, pitchShift, studioEq,
                            deEsser, transientShaper, softClipper, fetCompressor, optoLeveler, spaceReverb, echoDelay, mrToneEq, mrTuner, mrUtility, mrGlue, mrMuComp, mrDiodeCrush, mrCompero, mrOss, mrMultiComp, mrDoubler, mrAutoPitch, mrDenoise, mrFlanger, mrTremolo, mrAmp, mrToneShaper, mrPoorManTec, mrSolidEq, mrTape, mrVocalRider, mrSpectralDelay, mrGranular, mrBritie, mrMachinist, mrBoss, mrFabPi, mrSoother,
                            /* 46 reserved: retired built-in mrVocalStudio */
                            mrLovendor = 47, mrAir, mrClarAir };

    inline constexpr std::array<EffectType, 49> allEffectTypes {
        EffectType::eq, EffectType::studioEq, EffectType::mrFabPi, EffectType::mrToneEq, EffectType::mrToneShaper, EffectType::mrPoorManTec, EffectType::mrSolidEq, EffectType::filter, EffectType::compressor, EffectType::fetCompressor,
        EffectType::optoLeveler, EffectType::mrGlue, EffectType::mrMuComp, EffectType::mrDiodeCrush, EffectType::mrCompero, EffectType::mrOss, EffectType::mrBritie, EffectType::mrMultiComp, EffectType::mrVocalRider, EffectType::gate, EffectType::limiter,
        EffectType::deEsser, EffectType::mrSoother, EffectType::transientShaper, EffectType::softClipper, EffectType::spaceReverb, EffectType::echoDelay, EffectType::reverb, EffectType::delay, EffectType::mrSpectralDelay, EffectType::mrGranular, EffectType::chorus, EffectType::mrDoubler, EffectType::mrFlanger, EffectType::mrTremolo, EffectType::phaser, EffectType::saturator, EffectType::mrTape, EffectType::mrMachinist, EffectType::mrBoss, EffectType::mrLovendor, EffectType::mrAir, EffectType::mrClarAir, EffectType::mrAmp,
        EffectType::pitchShift, EffectType::mrAutoPitch, EffectType::mrDenoise, EffectType::mrTuner, EffectType::mrUtility };

    [[nodiscard]] const char* toString (EffectType) noexcept;            ///< stable id, e.g. "compressor"
    [[nodiscard]] const char* displayName (EffectType) noexcept;         ///< UI name, e.g. "Compressor"
    [[nodiscard]] const char* describe (EffectType) noexcept;            ///< one line for tooltips and the co-producer
    [[nodiscard]] std::optional<EffectType> effectTypeFromString (std::string_view) noexcept;
    [[nodiscard]] bool isRetiredNativeEffectId (std::string_view) noexcept;  ///< retired built-in native ids recognized for legacy load only
    [[nodiscard]] const char* retiredNativeEffectLabel (std::string_view) noexcept; ///< placeholder label for a retired built-in, or nullptr
    [[nodiscard]] bool supportsSidechain (EffectType) noexcept;          ///< the compressors, the gate, and Space and Echo (ducking key)

    struct ParamSpec
    {
        const char* id;          ///< stable, stored in song files
        const char* name;        ///< UI label
        const char* unit;        ///< "dB", "Hz", "ms", "%", "beats", ":1", "st" (semitones), "ct" (cents) or ""
        float min, max, defaultValue;
        bool logarithmic = false;  ///< knob travel is logarithmic (frequencies, times)
        bool toggle = false;       ///< 0 or 1
        const char* choices = nullptr;  ///< "Room|Hall|..": a stepped list, the value is the index (ADR-0102)
    };

    /** Number of entries in a choice parameter, 0 for any other kind. */
    [[nodiscard]] int choiceCount (const ParamSpec&) noexcept;
    /** The name of entry `index` (rounded, clamped) of a choice parameter, or empty. */
    [[nodiscard]] std::string choiceName (const ParamSpec&, float index);

    [[nodiscard]] const std::vector<ParamSpec>& paramSpecs (EffectType);
    [[nodiscard]] int paramIndex (EffectType, std::string_view id) noexcept;  ///< -1 if unknown

    inline constexpr int maxParams = 512;   ///< Mr. Fab-pi uses 454 params; Studio EQ uses 98 (ADR-0107, ADR-0108, ADR-0157)

    /** One built-in effect instance.
        Threading: prepare() and reset() on a non-audio thread while the effect is not processing.
        setParam() from any thread (lock-free). process() on the audio thread, no allocation. */
    class Effect
    {
    public:
        explicit Effect (EffectType t);
        virtual ~Effect() = default;

        [[nodiscard]] EffectType type() const noexcept { return effectType; }

        virtual void prepare (double sampleRate, int maximumBlockSize) = 0;
        virtual void reset() noexcept = 0;

        /** Optional transport beat position notification before process() (audio thread, noexcept).
            Allows tempo-synced modulators to remain beat-aligned across seeks and loops (ADR-0143). */
        virtual void setTransportBeat (double /*beat*/, bool /*playing*/) noexcept {}

        /** In-place stereo processing. sidechainL/R may be null (then the input keys itself).
            bpm is the song tempo, used by tempo-synced effects. */
        virtual void process (float* left, float* right, int numSamples,
                              const float* sidechainL, const float* sidechainR, double bpm) noexcept = 0;

        /** Extra delay this effect adds, in samples (the limiter's look-ahead). */
        [[nodiscard]] virtual int latencySamples() const noexcept { return 0; }

        void setParam (int index, float value) noexcept;
        [[nodiscard]] float param (int index) const noexcept;

        /** Gain reduction in dB (0 or negative) for meters; dynamics effects only. The Studio EQ reports
            where its dynamic band sits now, which is positive while it lifts. */
        [[nodiscard]] float gainReductionDb() const noexcept { return reduction.load (std::memory_order_relaxed); }

        /** Where a chorus or phaser sweep stands, 0..1 of a turn, for its editor; negative when the effect
            does not report one (ADR-0209). */
        [[nodiscard]] float sweepPhase() const noexcept { return sweep.load (std::memory_order_relaxed); }

        /** Optional per-instance non-parameter serialized state (e.g. Mr Denoise versioned noise profile).
            Called on non-audio threads only; implementations must publish updates lock-free to process(). */
        [[nodiscard]] virtual std::string saveState() const { return {}; }
        virtual void loadState (std::string_view) {}

        /** The sound into and out of this effect for its editor (ADR-0208). The engine feeds it around
            process(); reading it is a display matter, so it works through a const effect. */
        [[nodiscard]] InsertTap& insertTap() const noexcept { return tap; }

    protected:
        EffectType effectType;
        std::array<std::atomic<float>, maxParams> params;
        std::atomic<float> reduction { 0.0f };
        std::atomic<float> sweep { -1.0f };

    private:
        mutable InsertTap tap;
    };

    [[nodiscard]] std::unique_ptr<Effect> createEffect (EffectType);
}
