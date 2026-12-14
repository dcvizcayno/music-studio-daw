#include <ms/dsp/MrPoorManTec.h>

#include "Biquad.h"
#include "Glide.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace ms::dsp::mrPoorManTec
{
    namespace
    {
        constexpr double kTwoPi = 6.28318530717958647692;
        constexpr double kPassiveAtten = 0.1;   // Nominal -20 dB passive insertion loss
        constexpr double kPassiveRecov = 10.0;  // Nominal +20 dB line-amp recovery

        constexpr std::array<double, 6> kLfHz  { 20.0, 30.0, 40.0, 60.0, 70.0, 100.0 };
        constexpr std::array<double, 7> kHfHz  { 3000.0, 4000.0, 5000.0, 8000.0, 10000.0, 12000.0, 16000.0 };

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db / 20.0f);
        }

        /** Smooth nonlinear dial taper (0..10) so low settings (0.5..3) give fine mastering control
            while upper positions reach full vintage throw. */
        [[nodiscard]] double dialTaper (double dial0to10) noexcept
        {
            const double u = std::clamp (dial0to10 / 10.0, 0.0, 1.0);
            return 0.65 * u + 0.35 * u * u;
        }

        /** One-pole 12 Hz DC blocker to keep the line-amp output DC-free when driven hard. */
        struct DcBlocker
        {
            void prepare (double sr) noexcept
            {
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * 12.0 / std::max (8000.0, sr)), 0.90, 0.9998));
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

            float r = 0.9985f;
            float x1 = 0.0f;
            float y1 = 0.0f;
        };

        /** One complete stereo passive filter bank (used in pairs for click-free detent crossfades). */
        struct PassiveBank
        {
            std::array<detail::Biquad, 2> lfBoostShelf {};
            std::array<detail::Biquad, 2> lfAttenShelf {};
            std::array<detail::Biquad, 2> lfDipBell {};
            std::array<detail::Biquad, 2> hfBoostShelf {};
            std::array<detail::Biquad, 2> hfAttenShelf {};

            void clear() noexcept
            {
                for (size_t c = 0; c < 2; ++c)
                {
                    lfBoostShelf[c].clear();
                    lfAttenShelf[c].clear();
                    lfDipBell[c].clear();
                    hfBoostShelf[c].clear();
                    hfAttenShelf[c].clear();
                }
            }

            void configure (double sr, double lfHz, double hfHz,
                            double lfBoostDial, double lfAttenDial,
                            double hfBoostDial, double hfAttenDial) noexcept
            {
                const double nyqSafe = sr * 0.45;
                const double lfB = dialTaper (lfBoostDial);
                const double lfA = dialTaper (lfAttenDial);
                const double hfB = dialTaper (hfBoostDial);
                const double hfA = dialTaper (hfAttenDial);

                // Distinct LF shapes so simultaneous Boost + Atten produces the signature passive
                // sub/low lift paired with a clean upper-bass/low-mid dip (never cancels flat):
                // - Boost shelf lifts strongly at/below lfHz (up to +13.5 dB)
                // - Atten shelf hinges higher (~1.75 * lfHz) + gentle dip bell around 2.1 * lfHz (up to -16.5 dB)
                const double lfBoostDb = lfB * 13.5;
                const double lfAttenShelfDb = -lfA * 12.5;
                const double lfDipDb = -lfA * 4.5;

                // Shared HF selector with distinct boost vs attenuation corners:
                // - Boost forms a broad bright shelf starting at hfHz (up to +14.0 dB)
                // - Atten hinges slightly higher (~1.35 * hfHz) to form a musical shoulder when combined
                const double hfBoostDb = hfB * 14.0;
                const double hfAttenDb = -hfA * 15.0;

                const double fLfBoost = std::min (lfHz * 1.05, nyqSafe);
                const double fLfAtten = std::min (lfHz * 1.75, nyqSafe);
                const double fLfDip   = std::min (lfHz * 2.15, nyqSafe);
                const double fHfBoost = std::min (hfHz, nyqSafe);
                const double fHfAtten = std::min (hfHz * 1.32, nyqSafe);

                for (size_t c = 0; c < 2; ++c)
                {
                    lfBoostShelf[c].lowShelf  (sr, fLfBoost, lfBoostDb);
                    lfAttenShelf[c].lowShelf  (sr, fLfAtten, lfAttenShelfDb);
                    lfDipBell[c].peak         (sr, fLfDip,   0.72, lfDipDb);
                    hfBoostShelf[c].highShelf (sr, fHfBoost, hfBoostDb);
                    hfAttenShelf[c].highShelf (sr, fHfAtten, hfAttenDb);
                }
            }

            void processSample (float& sL, float& sR) noexcept
            {
                sL = hfAttenShelf[0].run (hfBoostShelf[0].run (lfDipBell[0].run (lfAttenShelf[0].run (lfBoostShelf[0].run (sL)))));
                sR = hfAttenShelf[1].run (hfBoostShelf[1].run (lfDipBell[1].run (lfAttenShelf[1].run (lfBoostShelf[1].run (sR)))));
            }
        };

        class MrPoorManTec final : public Effect
        {
        public:
            MrPoorManTec() : Effect (EffectType::mrPoorManTec) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                xfadeLength = std::max (16, static_cast<int> (std::lround (0.010 * sampleRate)));   // 10 ms detent crossfade
                lfBGlide.prepare (sampleRate, 6.0f);
                lfAGlide.prepare (sampleRate, 6.0f);
                hfBGlide.prepare (sampleRate, 6.0f);
                hfAGlide.prepare (sampleRate, 6.0f);
                tpGlide.prepare (sampleRate, 5.0f);
                outGlide.prepare (sampleRate, 5.0f);
                for (auto& d : dcBlock) d.prepare (sampleRate);
                reset();
            }

            void reset() noexcept override
            {
                activeBank = 0;
                banks[0].clear();
                banks[1].clear();
                xfadeRemaining = 0;
                activeLfIdx = std::clamp (static_cast<int> (std::lround (param (lfHzIndex))), 0, static_cast<int> (kLfHz.size()) - 1);
                activeHfIdx = std::clamp (static_cast<int> (std::lround (param (hfKHzIndex))), 0, static_cast<int> (kHfHz.size()) - 1);
                cachedLfB = cachedLfA = cachedHfB = cachedHfA = -1.0f;
                for (auto& d : dcBlock) d.reset();
                lfBGlide.reset();
                lfAGlide.reset();
                hfBGlide.reset();
                hfAGlide.reset();
                tpGlide.reset();
                outGlide.reset();
            }

            // Strictly 0 samples latency: NO oversampling anywhere in Mr PoorMan Tec.
            int latencySamples() const noexcept override { return 0; }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const float lfBTarget = std::clamp (param (lfBoostIndex), 0.0f, 10.0f);
                const float lfATarget = std::clamp (param (lfAttenIndex), 0.0f, 10.0f);
                const float hfBTarget = std::clamp (param (hfBoostIndex), 0.0f, 10.0f);
                const float hfATarget = std::clamp (param (hfAttenIndex), 0.0f, 10.0f);
                const int   lfIdx     = std::clamp (static_cast<int> (std::lround (param (lfHzIndex))), 0, static_cast<int> (kLfHz.size()) - 1);
                const int   hfIdx     = std::clamp (static_cast<int> (std::lround (param (hfKHzIndex))), 0, static_cast<int> (kHfHz.size()) - 1);
                const float tpDbTarget  = std::clamp (param (tpDriveIndex), 0.0f, 12.0f);
                const float outDbTarget = std::clamp (param (outputIndex), -24.0f, 12.0f);
                const float outGainTarget = std::fabs (outDbTarget) <= 1.0e-5f ? 1.0f : dbToGain (outDbTarget);

                // Click-free dual-bank 10 ms crossfade whenever LF or HF frequency detent changes
                if (lfIdx != activeLfIdx || hfIdx != activeHfIdx)
                {
                    const int nextBank = 1 - activeBank;
                    banks[static_cast<size_t> (nextBank)].clear();
                    banks[static_cast<size_t> (nextBank)].configure (
                        sampleRate,
                        kLfHz[static_cast<size_t> (lfIdx)],
                        kHfHz[static_cast<size_t> (hfIdx)],
                        lfBTarget, lfATarget, hfBTarget, hfATarget);
                    activeBank = nextBank;
                    activeLfIdx = lfIdx;
                    activeHfIdx = hfIdx;
                    xfadeRemaining = xfadeLength;
                    cachedLfB = lfBTarget;
                    cachedLfA = lfATarget;
                    cachedHfB = hfBTarget;
                    cachedHfA = hfATarget;
                }

                for (int i = 0; i < n; ++i)
                {
                    const float inL = sanitize (left[i]);
                    const float inR = sanitize (right[i]);

                    const float lfB = lfBGlide.next (lfBTarget);
                    const float lfA = lfAGlide.next (lfATarget);
                    const float hfB = hfBGlide.next (hfBTarget);
                    const float hfA = hfAGlide.next (hfATarget);
                    const float tpDb = tpGlide.next (tpDbTarget);
                    const float outGain = outGlide.next (outGainTarget);

                    if ((i & 7) == 0 && (std::fabs (lfB - cachedLfB) > 1.0e-4f || std::fabs (lfA - cachedLfA) > 1.0e-4f
                                      || std::fabs (hfB - cachedHfB) > 1.0e-4f || std::fabs (hfA - cachedHfA) > 1.0e-4f))
                    {
                        banks[static_cast<size_t> (activeBank)].configure (
                            sampleRate,
                            kLfHz[static_cast<size_t> (activeLfIdx)],
                            kHfHz[static_cast<size_t> (activeHfIdx)],
                            lfB, lfA, hfB, hfA);
                        cachedLfB = lfB;
                        cachedLfA = lfA;
                        cachedHfB = hfB;
                        cachedHfA = hfA;
                    }

                    // 1. Passive EQ network with nominal -20 dB insertion loss
                    float pL = static_cast<float> (static_cast<double> (inL) * kPassiveAtten);
                    float pR = static_cast<float> (static_cast<double> (inR) * kPassiveAtten);

                    const bool anyEq = (lfB > 1.0e-5f || lfA > 1.0e-5f || hfB > 1.0e-5f || hfA > 1.0e-5f || xfadeRemaining > 0);
                    if (anyEq)
                    {
                        if (xfadeRemaining > 0)
                        {
                            const int prevBank = 1 - activeBank;
                            float prevL = pL, prevR = pR;
                            float currL = pL, currR = pR;
                            banks[static_cast<size_t> (prevBank)].processSample (prevL, prevR);
                            banks[static_cast<size_t> (activeBank)].processSample (currL, currR);
                            const float alpha = 1.0f - static_cast<float> (xfadeRemaining) / static_cast<float> (xfadeLength);
                            pL = prevL * (1.0f - alpha) + currL * alpha;
                            pR = prevR * (1.0f - alpha) + currR * alpha;
                            --xfadeRemaining;
                        }
                        else
                        {
                            banks[static_cast<size_t> (activeBank)].processSample (pL, pR);
                        }
                    }

                    // 2. Calibrated Fairchild-style line amplifier (+20 dB recovery + TP Drive 0..+12 dB)
                    // Base-rate smooth soft-knee transfer curve (NO oversampling):
                    //   - At CAL (tpDb = 0 dB) and nominal -18 dBFS (0.126), small-signal gain is unity within < 0.02 dB
                    //     with virtually clean headroom.
                    //   - Raising TP Drive pushes into warm even+odd line-amp saturation without hard clipping or harsh aliasing.
                    const float recL = static_cast<float> (static_cast<double> (pL) * kPassiveRecov);
                    const float recR = static_cast<float> (static_cast<double> (pR) * kPassiveRecov);

                    const float driveLin = dbToGain (tpDb);
                    const float ampL = runLineAmp (recL, driveLin, tpDb, 0);
                    const float ampR = runLineAmp (recR, driveLin, tpDb, 1);

                    // 3. Clean post-amplifier Output trim (-24..+12 dB)
                    left[i]  = sanitize (ampL * outGain);
                    right[i] = sanitize (ampR * outGain);
                }
            }

        private:
            /** Conservative base-rate line amplifier (no oversampling):
                Small-signal gain at CAL = 1.0000; smooth soft-knee saturation scales musically with TP Drive. */
            float runLineAmp (float x, float driveLin, float tpDb, size_t ch) noexcept
            {
                const float driven = x * driveLin;
                // Soft algebraic saturation with mild 2nd-harmonic warmth proportional to drive above CAL.
                // Derivative at x = 0 is strictly 1.0 (exact small-signal calibration).
                constexpr float headroom = 2.6f;   // +8.3 dBFS soft saturation knee keeps CAL ultra-clean at -18 dBFS
                const float norm = driven / headroom;
                const float soft = driven / std::sqrt (1.0f + norm * norm);

                const float driveFrac = std::clamp (tpDb / 12.0f, 0.0f, 1.0f);
                const float evenAmt = 0.035f * driveFrac;
                const float colored = soft + evenAmt * (soft * soft) / (1.0f + std::fabs (soft));
                return evenAmt > 1.0e-5f ? dcBlock[ch].run (colored) : colored;
            }

            double sampleRate = 48000.0;
            int xfadeLength = 480;
            int xfadeRemaining = 0;
            int activeBank = 0;
            int activeLfIdx = 3;
            int activeHfIdx = 4;
            float cachedLfB = -1.0f, cachedLfA = -1.0f, cachedHfB = -1.0f, cachedHfA = -1.0f;

            std::array<PassiveBank, 2> banks {};
            std::array<DcBlocker, 2> dcBlock {};

            detail::Glide lfBGlide {};
            detail::Glide lfAGlide {};
            detail::Glide hfBGlide {};
            detail::Glide hfAGlide {};
            detail::Glide tpGlide {};
            detail::Glide outGlide {};
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "lfBoost",   "LF Boost",   "",   0.0f,  10.0f, 0.0f },
            ParamSpec { "lfAtten",   "LF Atten",   "",   0.0f,  10.0f, 0.0f },
            ParamSpec { "lfHz",      "LF Freq",    "",   0.0f,   5.0f, 3.0f, false, false, "20 Hz|30 Hz|40 Hz|60 Hz|70 Hz|100 Hz" },
            ParamSpec { "hfBoost",   "HF Boost",   "",   0.0f,  10.0f, 0.0f },
            ParamSpec { "hfAtten",   "HF Atten",   "",   0.0f,  10.0f, 0.0f },
            ParamSpec { "hfKHz",     "HF Freq",    "",   0.0f,   6.0f, 4.0f, false, false, "3 kHz|4 kHz|5 kHz|8 kHz|10 kHz|12 kHz|16 kHz" },
            ParamSpec { "tpDriveDb", "TP Drive",   "dB", 0.0f,  12.0f, 0.0f },
            ParamSpec { "outputDb",  "Output",     "dB", -24.0f, 12.0f, 0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrPoorManTec>();
    }

    double lfChoiceHz (int index) noexcept
    {
        return kLfHz[static_cast<size_t> (std::clamp (index, 0, static_cast<int> (kLfHz.size()) - 1))];
    }

    double hfChoiceHz (int index) noexcept
    {
        return kHfHz[static_cast<size_t> (std::clamp (index, 0, static_cast<int> (kHfHz.size()) - 1))];
    }
}
