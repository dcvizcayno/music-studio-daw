#include <ms/dsp/MrTape.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ms::dsp::mrTape
{
    namespace
    {
        constexpr double kTwoPi = 6.28318530717958647692;

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db / 20.0f);
        }

        /** Deterministic SplitMix64 PRNG for repeatable tape hiss when Noise = ON (SYS-03). */
        struct DeterministicNoise
        {
            uint64_t state = 0x9e3779b97f4a7c15ull;
            float lpState = 0.0f;

            void reset (uint64_t seed) noexcept
            {
                state = seed;
                lpState = 0.0f;
            }

            float nextTapeHiss() noexcept
            {
                uint64_t z = (state += 0x9e3779b97f4a7c15ull);
                z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
                z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
                z ^= (z >> 31);
                // Uniform [-1, 1] -> gentle tape-shaped noise (~-68 dBFS RMS)
                const float white = static_cast<float> (static_cast<int32_t> (z >> 32)) * (1.0f / 2147483648.0f);
                lpState = 0.55f * lpState + 0.45f * white;
                return lpState * 0.00075f;
            }
        };

        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * 15.0 / std::max (8000.0, sr)), 0.90, 0.9998));
                reset();
            }

            void reset() noexcept { x1 = 0.0f; y1 = 0.0f; }

            float run (float x) noexcept
            {
                const float y = x - x1 + r * y1;
                x1 = x;
                y1 = std::isfinite (y) ? y : 0.0f;
                return y1;
            }

            float r = 0.9985f, x1 = 0.0f, y1 = 0.0f;
        };

        /** Small power-of-two cubic fractional delay buffer for Wow & Flutter pitch modulation. */
        struct WowDelay
        {
            void allocate (int maxSamples)
            {
                uint32_t p = 64u;
                while (p < static_cast<uint32_t> (maxSamples + 8))
                    p <<= 1u;
                buf.assign (p, 0.0f);
                mask = p - 1u;
                writePos = 0u;
            }

            void clear() noexcept
            {
                std::fill (buf.begin(), buf.end(), 0.0f);
                writePos = 0u;
            }

            void push (float x) noexcept
            {
                buf[writePos] = x;
                writePos = (writePos + 1u) & mask;
            }

            [[nodiscard]] float read (double delaySamples) const noexcept
            {
                if (buf.empty())
                    return 0.0f;
                const double d = std::clamp (delaySamples, 1.0, static_cast<double> (mask - 4u));
                const double readIdx = static_cast<double> (writePos) - 1.0 - d;
                const auto i1 = static_cast<int64_t> (std::floor (readIdx));
                const float frac = static_cast<float> (readIdx - static_cast<double> (i1));
                const auto at = [this] (int64_t idx) noexcept { return buf[static_cast<uint32_t> (idx) & mask]; };

                const float ym1 = at (i1 - 1);
                const float y0  = at (i1);
                const float y1  = at (i1 + 1);
                const float y2  = at (i1 + 2);

                const float c0 = y0;
                const float c1 = 0.5f * (y1 - ym1);
                const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
                const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
                return ((c3 * frac + c2) * frac + c1) * frac + c0;
            }

            std::vector<float> buf;
            uint32_t mask = 0u;
            uint32_t writePos = 0u;
        };

        class MrTape final : public Effect
        {
        public:
            MrTape() : Effect (EffectType::mrTape) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                const int maxWowSamples = static_cast<int> (std::ceil (0.012 * sampleRate)) + 16;
                for (auto& w : wowLines) w.allocate (maxWowSamples);
                for (auto& d : dcBlock) d.prepare (sampleRate * 4.0);

                driveGlide.prepare (sampleRate, 5.0f);
                wowGlide.prepare (sampleRate, 8.0f);
                noiseGlide.prepare (sampleRate, 5.0f);
                mixGlide.prepare (sampleRate, 5.0f);
                outGlide.prepare (sampleRate, 5.0f);

                cachedSpeed = -1;
                cachedBump = -1.0f;
                cachedRoll = -1.0f;
                reset();
            }

            void reset() noexcept override
            {
                for (auto& os : oversamplers) os.clear();
                for (auto& b : headHpf) b.clear();
                for (auto& b : headBump) b.clear();
                for (auto& b : hfRoll) b.clear();
                for (auto& d : dcBlock) d.reset();
                for (auto& w : wowLines) w.clear();
                for (auto& d : dryDelay) d.fill (0.0f);
                dryDelayPos = 0;
                hystState = { 0.0f, 0.0f };
                wowPhase1 = 0.0;
                wowPhase2 = 0.0;
                reelAngle = 0.0;
                noiseGen[0].reset (0x544150454c000001ull);
                noiseGen[1].reset (0x5441504552000002ull);
                driveGlide.reset();
                wowGlide.reset();
                noiseGlide.reset();
                mixGlide.reset();
                outGlide.reset();
                telReel.store (0.0f, std::memory_order_relaxed);
                telSat.store (0.0f, std::memory_order_relaxed);
            }

            int latencySamples() const noexcept override { return detail::Oversampler4::latency; }   // 16 samples APDC

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const int speed = std::clamp (static_cast<int> (std::lround (param (speedIndex))), 0, 2);
                const float bumpDb = std::clamp (param (bumpIndex), 0.0f, 6.0f);
                const float hfRollHz = std::clamp (param (hfRollIndex), 6000.0f, 20000.0f);
                updateFilters (speed, bumpDb, hfRollHz);

                const float driveDbTarget = std::clamp (param (driveIndex), 0.0f, 24.0f);
                const float wowTarget     = std::clamp (param (wowFlutterIndex), 0.0f, 1.0f);
                const float noiseTarget   = param (noiseOnIndex) >= 0.5f ? 1.0f : 0.0f;
                const float mixTarget     = std::clamp (param (mixIndex), 0.0f, 1.0f);
                const float outDbTarget   = std::clamp (param (outputIndex), -18.0f, 12.0f);
                const float outTarget     = std::fabs (outDbTarget) <= 1.0e-5f ? 1.0f : dbToGain (outDbTarget);

                // Speed-dependent saturation character & reel speed
                const float speedSaturScale = speed == 0 ? 1.25f : (speed == 1 ? 1.0f : 0.78f);
                const double reelRadPerSample = (speed == 0 ? 1.6 : (speed == 1 ? 3.2 : 6.4)) / sampleRate;
                const double wowInc1 = 0.63 / sampleRate;   // Slow capstan wow (~0.63 Hz)
                const double wowInc2 = 5.71 / sampleRate;   // Tape guide flutter (~5.71 Hz)
                const double msToSamples = sampleRate * 0.001;

                float blockPeakSat = 0.0f;
                float* io[2] = { left, right };

                for (int i = 0; i < n; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    // Exact 16-sample latency-aligned dry delay buffer for phase-coherent parallel Mix
                    const float alignedDryL = dryDelay[0][static_cast<size_t> (dryDelayPos)];
                    const float alignedDryR = dryDelay[1][static_cast<size_t> (dryDelayPos)];
                    dryDelay[0][static_cast<size_t> (dryDelayPos)] = inL;
                    dryDelay[1][static_cast<size_t> (dryDelayPos)] = inR;
                    if (++dryDelayPos >= detail::Oversampler4::latency)
                        dryDelayPos = 0;

                    const float driveDb  = driveGlide.next (driveDbTarget);
                    const float wowAmt   = wowGlide.next (wowTarget);
                    const float noiseAmt = noiseGlide.next (noiseTarget);
                    const float mix      = mixGlide.next (mixTarget);
                    const float outGain  = outGlide.next (outTarget);

                    const float driveLin = dbToGain (driveDb);
                    // Gentle makeup compensation so driving 0..24 dB builds glue/thickness rather than blasting volume,
                    // while all 3 tape speeds (7.5 / 15 / 30 IPS) remain level-matched at small signal.
                    const float makeup = 1.0f / (std::pow (std::max (1.0f, driveLin), 0.72f) * speedSaturScale);
                    const float effDrive = driveLin * speedSaturScale;

                    // Advance deterministic Wow & Flutter oscillators
                    const double modL = std::sin (kTwoPi * wowPhase1) * 0.72 + std::sin (kTwoPi * wowPhase2) * 0.28;
                    const double modR = std::sin (kTwoPi * wowPhase1 + 0.35) * 0.72 + std::sin (kTwoPi * wowPhase2 + 0.85) * 0.28;
                    wowPhase1 += wowInc1; if (wowPhase1 >= 1.0) wowPhase1 -= 1.0;
                    wowPhase2 += wowInc2; if (wowPhase2 >= 1.0) wowPhase2 -= 1.0;

                    float wet[2] {};
                    for (int c = 0; c < 2; ++c)
                    {
                        const auto ch = static_cast<size_t> (c);
                        float s = (c == 0 ? inL : inR);

                        // Optional tape hiss (STRICTLY ZERO when noiseAmt == 0 -> silent stems stay exact 0.0f)
                        if (noiseAmt > 1.0e-6f)
                            s += noiseGen[ch].nextTapeHiss() * noiseAmt;

                        // 1. Head bump + sub-head rolloff before tape saturation
                        s = headHpf[ch].run (s);
                        if (useHeadBump)
                            s = headBump[ch].run (s);

                        // 2. 4x oversampled asymmetric magnetic hysteresis-style saturation
                        float up[4] {};
                        oversamplers[ch].upsample (s, up);
                        for (int k = 0; k < 4; ++k)
                        {
                            const float driven = up[k] * effDrive;
                            // Mild hysteresis memory (one-pole magnetic flux lag blended into bias)
                            hystState[ch] = 0.82f * hystState[ch] + 0.18f * std::clamp (driven, -3.0f, 3.0f);
                            const float mag = driven + 0.08f * hystState[ch];
                            // Soft odd+even magnetic saturation (tanh + mild 2nd harmonic asymmetry)
                            const float sat = std::tanh (mag) + 0.03f * (mag * mag) / (1.0f + std::fabs (mag));
                            blockPeakSat = std::max (blockPeakSat, std::min (1.0f, std::fabs (mag) * 0.45f));
                            up[k] = dcBlock[ch].run (sat) * makeup;
                        }
                        s = oversamplers[ch].downsample (up);

                        // 3. Smooth tape HF roll-off / self-erasure filter
                        if (useHfRoll)
                            s = hfRoll[ch].run (s);

                        // 4. Optional Wow & Flutter micro-delay modulation (bypassed completely at 0%)
                        wowLines[ch].push (s);
                        if (wowAmt > 1.0e-5f)
                        {
                            const double mod = (c == 0 ? modL : modR);
                            const double baseMs = 2.5;
                            const double depthMs = static_cast<double> (wowAmt) * 2.1;
                            s = wowLines[ch].read ((baseMs + mod * depthMs) * msToSamples);
                        }

                        wet[c] = s;
                    }

                    // Exact 16-sample latency-aligned dry passthrough at Mix = 0% and Output = 0 dB
                    if (mix <= 1.0e-6f && mixTarget <= 1.0e-6f && std::fabs (outGain - 1.0f) <= 1.0e-6f)
                    {
                        io[0][i] = alignedDryL;
                        io[1][i] = alignedDryR;
                    }
                    else
                    {
                        const float outL = (alignedDryL * (1.0f - mix) + wet[0] * mix) * outGain;
                        const float outR = (alignedDryR * (1.0f - mix) + wet[1] * mix) * outGain;
                        io[0][i] = sanitize (outL);
                        io[1][i] = sanitize (outR);
                    }

                    reelAngle += reelRadPerSample;
                    if (reelAngle >= kTwoPi)
                        reelAngle -= kTwoPi;
                }

                telReel.store (static_cast<float> (reelAngle), std::memory_order_relaxed);
                telSat.store (blockPeakSat, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                return { telReel.load (std::memory_order_relaxed),
                         telSat.load (std::memory_order_relaxed) };
            }

        private:
            void updateFilters (int speed, float bumpDb, float hfRollHz) noexcept
            {
                if (speed == cachedSpeed && bumpDb == cachedBump && hfRollHz == cachedRoll)
                    return;
                cachedSpeed = speed;
                cachedBump = bumpDb;
                cachedRoll = hfRollHz;

                const double nyqSafe = sampleRate * 0.45;
                // Tape speed physics: 7.5 IPS = deeper bump (55 Hz) & darker top; 15 IPS = 85 Hz classic; 30 IPS = 120 Hz tight & open
                const double hpfHz  = speed == 0 ? 22.0 : (speed == 1 ? 28.0 : 38.0);
                const double bumpHz = speed == 0 ? 55.0 : (speed == 1 ? 85.0 : 120.0);
                const double speedTopHz = speed == 0 ? 10500.0 : (speed == 1 ? 16500.0 : 21000.0);
                const double effRollHz = std::min (static_cast<double> (hfRollHz), speedTopHz);

                useHeadBump = bumpDb > 0.01f;
                useHfRoll = effRollHz < 19800.0 && effRollHz < nyqSafe;

                for (size_t c = 0; c < 2; ++c)
                {
                    headHpf[c].highPass (sampleRate, std::min (hpfHz, nyqSafe), 0.7071);
                    if (useHeadBump)
                        headBump[c].peak (sampleRate, std::min (bumpHz, nyqSafe), 1.15, static_cast<double> (bumpDb));
                    if (useHfRoll)
                        hfRoll[c].lowPass (sampleRate, std::min (effRollHz, nyqSafe), 0.68);
                }
            }

            double sampleRate = 48000.0;
            int cachedSpeed = -1;
            float cachedBump = -1.0f;
            float cachedRoll = -1.0f;
            bool useHeadBump = true;
            bool useHfRoll = true;

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<detail::Biquad, 2> headHpf {};
            std::array<detail::Biquad, 2> headBump {};
            std::array<detail::Biquad, 2> hfRoll {};
            std::array<DcBlocker, 2> dcBlock {};
            std::array<WowDelay, 2> wowLines {};
            std::array<DeterministicNoise, 2> noiseGen {};
            std::array<float, 2> hystState { 0.0f, 0.0f };

            std::array<std::array<float, detail::Oversampler4::latency>, 2> dryDelay {};
            int dryDelayPos = 0;

            double wowPhase1 = 0.0;
            double wowPhase2 = 0.0;
            double reelAngle = 0.0;

            detail::Glide driveGlide {};
            detail::Glide wowGlide {};
            detail::Glide noiseGlide {};
            detail::Glide mixGlide {};
            detail::Glide outGlide {};

            std::atomic<float> telReel { 0.0f };
            std::atomic<float> telSat { 0.0f };
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "speed",      "Tape speed",    "IPS", 0.0f,     2.0f,     1.0f,     false, false, "7.5 IPS|15 IPS|30 IPS" },
            ParamSpec { "driveDb",    "Drive",         "dB",  0.0f,    24.0f,     4.0f },
            ParamSpec { "bumpDb",     "Head bump",     "dB",  0.0f,     6.0f,     1.5f },
            ParamSpec { "hfRollHz",   "HF roll-off",   "Hz",  6000.0f, 20000.0f, 15000.0f,  true },
            ParamSpec { "wowFlutter", "Wow & flutter", "%",   0.0f,     1.0f,     0.0f },
            ParamSpec { "noiseOn",    "Tape hiss",     "",    0.0f,     1.0f,     0.0f,     false, true },
            ParamSpec { "mix",        "Mix",           "%",   0.0f,     1.0f,     1.0f },
            ParamSpec { "outputDb",   "Output",        "dB",  -18.0f,  12.0f,     0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrTape>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrTape)
            return {};
        return static_cast<const MrTape&> (fx).telemetry();
    }
}
