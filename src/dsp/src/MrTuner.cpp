#include <ms/dsp/MrTuner.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

namespace ms::dsp::mrTuner
{
    namespace
    {
        class MrTunerEffect final : public Effect
        {
        public:
            static constexpr int ringSize = 16384;   // power of two; >= 8192 for 192 kHz low-bass analysis
            static constexpr int ringMask = ringSize - 1;

            MrTunerEffect() : Effect (EffectType::mrTuner)
            {
                ring.assign (static_cast<size_t> (ringSize), 0.0f);
            }

            void prepare (double sr, int) override
            {
                const double validSr = (std::isfinite (sr) && sr > 0.0) ? sr : 48000.0;
                srAtomic.store (validSr, std::memory_order_relaxed);
                muteStep = static_cast<float> (1.0 / std::max (1.0, 0.005 * validSr));   // 5 ms click-free mute ramp
                reset();
            }

            void reset() noexcept override
            {
                std::fill (ring.begin(), ring.end(), 0.0f);
                writePos.store (0, std::memory_order_release);
                totalWritten.store (0, std::memory_order_release);
                muteGain = param (muteIndex) >= 0.5f ? 0.0f : 1.0f;
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                // 1. Lock-free push of mono sum into preallocated ring buffer (zero allocs/locks)
                int w = writePos.load (std::memory_order_relaxed);
                for (int i = 0; i < numSamples; ++i)
                {
                    const float l = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float r = std::isfinite (right[i]) ? right[i] : 0.0f;
                    ring[static_cast<size_t> (w)] = 0.5f * (l + r);
                    w = (w + 1) & ringMask;
                }
                writePos.store (w, std::memory_order_release);
                totalWritten.fetch_add (static_cast<std::uint64_t> (numSamples), std::memory_order_release);

                // 2. Bit-transparent dry passthrough when unmuted, or 5 ms click-free mute ramp
                const float target = param (muteIndex) >= 0.5f ? 0.0f : 1.0f;
                if (target >= 0.9999f && muteGain >= 0.9999f)
                    return;   // exact bit-identical dry passthrough

                for (int i = 0; i < numSamples; ++i)
                {
                    if (muteGain < target)
                        muteGain = std::min (target, muteGain + muteStep);
                    else if (muteGain > target)
                        muteGain = std::max (target, muteGain - muteStep);
                    left[i] *= muteGain;
                    right[i] *= muteGain;
                }
            }

            [[nodiscard]] int copyInput (float* dest, int count) const noexcept
            {
                const auto total = totalWritten.load (std::memory_order_acquire);
                const int avail = static_cast<int> (std::min<std::uint64_t> (total, static_cast<std::uint64_t> (ringSize - 256)));
                const int n = std::min (count, avail);
                if (n <= 0)
                    return 0;

                const int w = writePos.load (std::memory_order_acquire);
                int start = (w - n) & ringMask;
                for (int i = 0; i < n; ++i)
                {
                    dest[i] = ring[static_cast<size_t> (start)];
                    start = (start + 1) & ringMask;
                }
                return n;
            }

            [[nodiscard]] double currentSampleRate() const noexcept
            {
                return srAtomic.load (std::memory_order_relaxed);
            }

            [[nodiscard]] std::uint64_t writtenCount() const noexcept
            {
                return totalWritten.load (std::memory_order_acquire);
            }

        private:
            std::vector<float> ring;
            std::atomic<int> writePos { 0 };
            std::atomic<std::uint64_t> totalWritten { 0 };
            std::atomic<double> srAtomic { 48000.0 };
            float muteGain = 1.0f;
            float muteStep = 1.0f / 240.0f;
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "refHz", "A4 Ref", "Hz", 430.0f, 450.0f, 440.0f, false, false },
            ParamSpec { "mute",  "Mute",   "",   0.0f,   1.0f,   0.0f,   false, true  }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrTunerEffect>();
    }

    int readInput (const Effect& fx, float* dest, int count) noexcept
    {
        const auto* t = dynamic_cast<const MrTunerEffect*> (&fx);
        return (t != nullptr && dest != nullptr && count > 0) ? t->copyInput (dest, count) : 0;
    }

    double sampleRateOf (const Effect& fx) noexcept
    {
        const auto* t = dynamic_cast<const MrTunerEffect*> (&fx);
        return t != nullptr ? t->currentSampleRate() : 48000.0;
    }

    std::uint64_t samplesWritten (const Effect& fx) noexcept
    {
        const auto* t = dynamic_cast<const MrTunerEffect*> (&fx);
        return t != nullptr ? t->writtenCount() : 0;
    }
}
