#include <ms/dsp/MrAmp.h>

#include "Biquad.h"
#include "Glide.h"
#include "Oversampler4.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>

namespace ms::dsp::mrAmp
{
    struct PreparedIrBank
    {
        IrBankInfo info {};
        std::array<bool, 2> hasSlot { false, false };
        std::array<int, 2> numParts { 0, 0 };
        std::array<int, 2> part0Len { 0, 0 };
        // [slot][ch][tap]
        std::array<std::array<std::array<float, irPartSize>, 2>, 2> part0 {};
        // [slot][ch][part][2*k] (partitions 1..irMaxParts-1)
        std::array<std::array<std::array<std::array<float, irFftSize * 2>, irMaxParts>, 2>, 2> partSpec {};
    };

    namespace
    {
        constexpr double kPi    = 3.14159265358979323846;
        constexpr double kTwoPi = 6.28318530717958647692;

        /** Zero-allocation iterative radix-2 FFT / IFFT of fixed length irFftSize (512).
            `buf` holds 512 interleaved complex pairs [re0, im0, re1, im1, ...]. */
        void fft512 (std::array<float, irFftSize * 2>& buf, bool inverse) noexcept
        {
            constexpr int N = irFftSize;
            for (int i = 1, j = 0; i < N; ++i)
            {
                int bit = N >> 1;
                for (; (j & bit) != 0; bit >>= 1)
                    j ^= bit;
                j ^= bit;
                if (i < j)
                {
                    std::swap (buf[static_cast<size_t> (2 * i)],     buf[static_cast<size_t> (2 * j)]);
                    std::swap (buf[static_cast<size_t> (2 * i + 1)], buf[static_cast<size_t> (2 * j + 1)]);
                }
            }

            const double dir = inverse ? 1.0 : -1.0;
            for (int len = 2; len <= N; len <<= 1)
            {
                const int half = len >> 1;
                const double ang = dir * kTwoPi / static_cast<double> (len);
                const float wLenRe = static_cast<float> (std::cos (ang));
                const float wLenIm = static_cast<float> (std::sin (ang));

                for (int i = 0; i < N; i += len)
                {
                    float wRe = 1.0f;
                    float wIm = 0.0f;
                    for (int j = 0; j < half; ++j)
                    {
                        const size_t u = static_cast<size_t> (2 * (i + j));
                        const size_t v = static_cast<size_t> (2 * (i + j + half));
                        const float vRe = buf[v] * wRe - buf[v + 1] * wIm;
                        const float vIm = buf[v] * wIm + buf[v + 1] * wRe;
                        const float uRe = buf[u];
                        const float uIm = buf[u + 1];
                        buf[u]     = uRe + vRe;
                        buf[u + 1] = uIm + vIm;
                        buf[v]     = uRe - vRe;
                        buf[v + 1] = uIm - vIm;

                        const float nextRe = wRe * wLenRe - wIm * wLenIm;
                        wIm = wRe * wLenIm + wIm * wLenRe;
                        wRe = nextRe;
                    }
                }
            }

            if (inverse)
            {
                constexpr float scale = 1.0f / static_cast<float> (N);
                for (auto& v : buf)
                    v *= scale;
            }
        }

        /** Windowed-sinc resampler preserving unity impulse energy (scales by srcSr / dstSr). */
        std::vector<float> resampleIrChannel (const std::vector<float>& src, double srcSr, double dstSr)
        {
            if (src.empty())
                return {};
            if (srcSr <= 0.0) srcSr = dstSr;
            if (dstSr <= 0.0) dstSr = 48000.0;

            if (std::abs (srcSr - dstSr) < 1.0e-3)
            {
                const size_t n = std::min (src.size(), static_cast<size_t> (maxIrSamples));
                std::vector<float> out (n);
                for (size_t i = 0; i < n; ++i)
                    out[i] = std::isfinite (src[i]) ? std::clamp (src[i], -32.0f, 32.0f) : 0.0f;
                return out;
            }

            const double ratio = dstSr / srcSr;
            const size_t outLen = std::min<size_t> (
                static_cast<size_t> (maxIrSamples),
                std::max<size_t> (1, static_cast<size_t> (std::ceil (static_cast<double> (src.size()) * ratio))));

            constexpr int halfWidth = 8;
            const double cutoff = std::min (1.0, ratio);   // anti-alias when downsampling
            const double gainScale = (srcSr / dstSr) * cutoff;

            std::vector<float> out (outLen, 0.0f);
            for (size_t i = 0; i < outLen; ++i)
            {
                const double srcPos = static_cast<double> (i) / ratio;
                const int centre = static_cast<int> (std::floor (srcPos));
                double sum = 0.0;
                for (int k = centre - halfWidth + 1; k <= centre + halfWidth; ++k)
                {
                    if (k < 0 || k >= static_cast<int> (src.size()))
                        continue;
                    const double d = srcPos - static_cast<double> (k);
                    const double x = d * cutoff;
                    const double sinc = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (kPi * x) / (kPi * x);
                    const double u = (d + static_cast<double> (halfWidth)) / static_cast<double> (2 * halfWidth);
                    const double win = (u >= 0.0 && u <= 1.0)
                        ? (0.42 - 0.5 * std::cos (kTwoPi * u) + 0.08 * std::cos (2.0 * kTwoPi * u))
                        : 0.0;
                    const float s = src[static_cast<size_t> (k)];
                    if (std::isfinite (s))
                        sum += static_cast<double> (s) * sinc * win;
                }
                out[i] = static_cast<float> (std::clamp (sum * gainScale, -32.0, 32.0));
            }
            return out;
        }

        int measureAlignmentLag (const std::vector<float>& aL, const std::vector<float>& aR,
                                 const std::vector<float>& bL, const std::vector<float>& bR)
        {
            const size_t lenA = std::max (aL.size(), aR.size());
            const size_t lenB = std::max (bL.size(), bR.size());
            if (lenA == 0 || lenB == 0)
                return 0;

            auto monoAt = [] (const std::vector<float>& l, const std::vector<float>& r, size_t i) -> double
            {
                const double lv = i < l.size() ? static_cast<double> (l[i]) : 0.0;
                const double rv = i < r.size() ? static_cast<double> (r[i]) : lv;
                return 0.5 * (lv + rv);
            };

            const int maxLag = std::min<int> (512, static_cast<int> (std::max (lenA, lenB)) - 1);
            if (maxLag <= 0)
                return 0;

            int bestLag = 0;
            double bestCorr = -1.0e30;
            for (int lag = -maxLag; lag <= maxLag; ++lag)
            {
                double corr = 0.0;
                const int startN = std::max (0, -lag);
                const int endN = std::min (static_cast<int> (lenA), static_cast<int> (lenB) - lag);
                for (int n = startN; n < endN; ++n)
                    corr += monoAt (aL, aR, static_cast<size_t> (n))
                          * monoAt (bL, bR, static_cast<size_t> (n + lag));
                if (corr > bestCorr + 1.0e-12
                    || (std::abs (corr - bestCorr) <= 1.0e-12 && std::abs (lag) < std::abs (bestLag)))
                {
                    bestCorr = corr;
                    bestLag = lag;
                }
            }
            return bestCorr > 1.0e-9 ? bestLag : 0;
        }

        std::vector<float> shiftChannel (const std::vector<float>& src, int lag)
        {
            if (src.empty() || lag == 0)
                return src;
            const int n = static_cast<int> (src.size());
            const int outN = std::min (maxIrSamples, std::max (n, n - lag));
            std::vector<float> out (static_cast<size_t> (std::max (1, outN)), 0.0f);
            for (int i = 0; i < static_cast<int> (out.size()); ++i)
            {
                const int srcIdx = i + lag;
                if (srcIdx >= 0 && srcIdx < n)
                    out[static_cast<size_t> (i)] = src[static_cast<size_t> (srcIdx)];
            }
            return out;
        }

        void populateSlot (PreparedIrBank& bank, int slot,
                           const std::vector<float>& chL, const std::vector<float>& chR)
        {
            const size_t len = std::min<size_t> (static_cast<size_t> (maxIrSamples), std::max (chL.size(), chR.size()));
            if (len == 0)
                return;

            bank.hasSlot[static_cast<size_t> (slot)] = true;
            bank.part0Len[static_cast<size_t> (slot)] = static_cast<int> (std::min<size_t> (len, static_cast<size_t> (irPartSize)));
            const int parts = static_cast<int> ((len + static_cast<size_t> (irPartSize) - 1) / static_cast<size_t> (irPartSize));
            bank.numParts[static_cast<size_t> (slot)] = std::min (parts, irMaxParts);

            const std::vector<float>* chans[2] = { &chL, chR.empty() ? &chL : &chR };
            for (size_t c = 0; c < 2; ++c)
            {
                const auto& src = *chans[c];
                for (int k = 0; k < bank.part0Len[static_cast<size_t> (slot)]; ++k)
                    bank.part0[static_cast<size_t> (slot)][c][static_cast<size_t> (k)] =
                        static_cast<size_t> (k) < src.size() ? src[static_cast<size_t> (k)] : 0.0f;

                for (int p = 1; p < bank.numParts[static_cast<size_t> (slot)]; ++p)
                {
                    std::array<float, irFftSize * 2> buf {};
                    const size_t base = static_cast<size_t> (p * irPartSize);
                    for (int k = 0; k < irPartSize && base + static_cast<size_t> (k) < src.size(); ++k)
                        buf[static_cast<size_t> (2 * k)] = src[base + static_cast<size_t> (k)];
                    fft512 (buf, false);
                    bank.partSpec[static_cast<size_t> (slot)][c][static_cast<size_t> (p)] = buf;
                }
            }
        }

        [[nodiscard]] float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db / 20.0f);
        }

        /** One-pole DC blocker for asymmetric tube waveshaper stages. */
        struct DcBlocker
        {
            void prepare (double sr, double fc = 18.0) noexcept
            {
                r = static_cast<float> (std::clamp (1.0 - (kTwoPi * fc / std::max (8000.0, sr)), 0.90, 0.9997));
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

            float r = 0.998f;
            float x1 = 0.0f;
            float y1 = 0.0f;
        };

        /** Smooth asymmetric triode waveshaper: soft positive grid compression + warm even-harmonic bias. */
        [[nodiscard]] float triodeShape (float x, float bias, float asym) noexcept
        {
            const float shifted = x + bias;
            const float shaped = shifted >= 0.0f
                ? std::tanh (shifted * (1.0f + asym)) / (1.0f + asym * 0.5f)
                : std::tanh (shifted);
            const float zeroRef = bias >= 0.0f
                ? std::tanh (bias * (1.0f + asym)) / (1.0f + asym * 0.5f)
                : std::tanh (bias);
            return shaped - zeroRef;
        }

        class MrAmp final : public Effect
        {
        public:
            MrAmp() : Effect (EffectType::mrAmp) {}

            void prepare (double sr, int) override
            {
                sampleRate = std::max (8000.0, sr);
                inGlide.prepare (sampleRate, 5.0f);
                driveGlide.prepare (sampleRate, 5.0f);
                outGlide.prepare (sampleRate, 5.0f);
                cabMixGlide.prepare (sampleRate, 5.0f);
                irModeGlide.prepare (sampleRate, 5.0f);
                irBlendGlide.prepare (sampleRate, 5.0f);
                irTrimGlide.prepare (sampleRate, 5.0f);
                cachedMode = -1;
                cachedCab = -1;
                cachedBass = cachedMid = cachedTreble = cachedPres = -1.0e6f;
                lastOversample = param (oversampleIndex) >= 0.5f;
                reset();
            }

            void reset() noexcept override
            {
                for (auto& os : oversamplers) os.clear();
                for (auto& ch : preHpf) ch.clear();
                for (auto& ch : preMid) ch.clear();
                for (auto& ch : stage1Dc) ch.reset();
                for (auto& ch : stage2Dc) ch.reset();
                for (auto& ch : postDc) ch.reset();
                for (auto& ch : toneStack) for (auto& b : ch) b.clear();
                for (auto& ch : cabFilters) for (auto& b : ch) b.clear();
                for (auto& xf : irXFrame) xf.fill (0.0f);
                for (auto& chFdl : irFdl) for (auto& f : chFdl) f.fill (0.0f);
                for (auto& slotOut : irTailOut) for (auto& chOut : slotOut) chOut.fill (0.0f);
                irBlockPos = 0;
                irFdlHead = 0;
                inGlide.reset();
                driveGlide.reset();
                outGlide.reset();
                cabMixGlide.reset();
                irModeGlide.reset();
                irBlendGlide.reset();
                irTrimGlide.reset();
            }

            void installIrBank (std::shared_ptr<const PreparedIrBank> bank)
            {
                const std::lock_guard<std::mutex> g (irPublishMutex);
                const PreparedIrBank* ptr = bank.get();
                if (bank != nullptr)
                    ownedBanks.push_back (std::move (bank));
                activeBank.store (ptr, std::memory_order_release);
                // Safe retirement: keep the active bank plus any bank still seen by the audio thread.
                const PreparedIrBank* ack = audioAckBank.load (std::memory_order_acquire);
                if (ownedBanks.size() > 8)
                {
                    ownedBanks.erase (
                        std::remove_if (ownedBanks.begin(), ownedBanks.end(),
                                        [ptr, ack] (const std::shared_ptr<const PreparedIrBank>& b)
                                        {
                                            return b.get() != ptr && b.get() != ack;
                                        }),
                        ownedBanks.end());
                }
            }

            [[nodiscard]] IrBankInfo currentBankInfo() const noexcept
            {
                return bankInfo (activeBank.load (std::memory_order_acquire));
            }

            int latencySamples() const noexcept override
            {
                return param (oversampleIndex) >= 0.5f ? detail::Oversampler4::latency : 0;
            }

            void process (float* left, float* right, int n, const float*, const float*, double) noexcept override
            {
                if (n <= 0 || left == nullptr || right == nullptr)
                    return;

                const int mode = std::clamp (static_cast<int> (std::lround (param (modeIndex))), 0, 2);
                const bool useOs = param (oversampleIndex) >= 0.5f;
                const int cabModel = std::clamp (static_cast<int> (std::lround (param (cabModelIndex))), 0, 3);
                const float cabMixTarget = param (cabBypassIndex) >= 0.5f ? 0.0f : 1.0f;
                const float irModeTarget = param (cabModeIndex) >= 0.5f ? 1.0f : 0.0f;
                const float irBlendTarget = std::clamp (param (irBlendIndex), 0.0f, 1.0f);
                const float irTrimTarget = dbToGain (std::clamp (param (irTrimIndex), -18.0f, 18.0f));

                const PreparedIrBank* bank = activeBank.load (std::memory_order_acquire);
                audioAckBank.store (bank, std::memory_order_release);
                const bool hasAnyIr = bank != nullptr && (bank->hasSlot[0] || bank->hasSlot[1]);

                if (useOs != lastOversample)
                {
                    lastOversample = useOs;
                    for (auto& os : oversamplers) os.clear();
                    for (auto& d : stage1Dc) d.prepare (useOs ? sampleRate * 4.0 : sampleRate, 18.0);
                    for (auto& d : stage2Dc) d.prepare (useOs ? sampleRate * 4.0 : sampleRate, 18.0);
                }

                updatePreFilters (mode, useOs);
                updateToneStack();
                updateCabinet (cabModel);

                const float inTarget = dbToGain (std::clamp (param (inputIndex), -18.0f, 18.0f));
                const float driveTarget = std::clamp (param (driveIndex), 0.0f, 1.0f);
                const float outTarget = dbToGain (std::clamp (param (outputIndex), -24.0f, 12.0f));

                float* io[2] = { left, right };

                for (int i = 0; i < n; ++i)
                {
                    const float inGain = inGlide.next (inTarget);
                    const float drive = driveGlide.next (driveTarget);
                    const float outGain = outGlide.next (outTarget);
                    const float cabMix = cabMixGlide.next (cabMixTarget);
                    const float irMode = irModeGlide.next (irModeTarget);
                    const float irBlend = irBlendGlide.next (irBlendTarget);
                    const float irTrim = irTrimGlide.next (irTrimTarget);

                    const int pos = irBlockPos;
                    const bool runIr = hasAnyIr && (irMode > 1.0e-5f || irModeTarget > 0.5f);

                    for (int c = 0; c < 2; ++c)
                    {
                        const auto ch = static_cast<size_t> (c);
                        float x = sanitize (io[c][i]) * inGain;

                        // Pre-shaping input filter (tighten low strings + subtle voicing push)
                        x = preHpf[ch].run (x);
                        x = preMid[ch].run (x);

                        // Nonlinear tube amp core (4x oversampled or 1x direct)
                        if (useOs)
                        {
                            float up[4] {};
                            oversamplers[ch].upsample (x, up);
                            for (int k = 0; k < 4; ++k)
                                up[k] = runAmpCore (up[k], mode, drive, ch);
                            x = oversamplers[ch].downsample (up);
                        }
                        else
                        {
                            x = runAmpCore (x, mode, drive, ch);
                        }

                        // Remove any residual DC offset from asymmetric power-stage clipping (even with Cab Bypass)
                        x = postDc[ch].run (x);

                        // Passive-inspired 3-band Tone Stack + Presence
                        for (auto& b : toneStack[ch])
                            x = b.run (x);

                        // Built-in speaker cabinet filter (always kept warm so switching is click-free,
                        // and weighted strictly 0 when User IR mode is active to prevent double cabinet processing).
                        float builtInCab = x;
                        for (auto& b : cabFilters[ch])
                            builtInCab = b.run (builtInCab);

                        // Zero-latency User Cabinet IR A/B convolver (always fed xFrame so transitions are clean).
                        irXFrame[ch][static_cast<size_t> (irPartSize + pos)] = x;
                        float userCab = x;
                        if (runIr)
                        {
                            float yA = 0.0f;
                            float yB = 0.0f;
                            if (bank->hasSlot[0])
                            {
                                const int p0 = bank->part0Len[0];
                                const auto& taps = bank->part0[0][ch];
                                const auto& xf = irXFrame[ch];
                                float acc = irTailOut[0][ch][static_cast<size_t> (pos)];
                                for (int k = 0; k < p0; ++k)
                                    acc += taps[static_cast<size_t> (k)] * xf[static_cast<size_t> (irPartSize + pos - k)];
                                yA = acc;
                            }
                            if (bank->hasSlot[1])
                            {
                                const int p0 = bank->part0Len[1];
                                const auto& taps = bank->part0[1][ch];
                                const auto& xf = irXFrame[ch];
                                float acc = irTailOut[1][ch][static_cast<size_t> (pos)];
                                for (int k = 0; k < p0; ++k)
                                    acc += taps[static_cast<size_t> (k)] * xf[static_cast<size_t> (irPartSize + pos - k)];
                                yB = acc;
                            }
                            if (bank->hasSlot[0] && bank->hasSlot[1])
                                userCab = (yA * (1.0f - irBlend) + yB * irBlend) * irTrim;
                            else if (bank->hasSlot[0])
                                userCab = yA * irTrim;
                            else if (bank->hasSlot[1])
                                userCab = yB * irTrim;
                        }

                        // Select Built-in OR User IR (never cascaded -> zero double cabinet processing).
                        const float activeCab = builtInCab * (1.0f - irMode) + userCab * irMode;
                        const float finalSample = (x * (1.0f - cabMix) + activeCab * cabMix) * outGain;
                        io[c][i] = sanitize (finalSample);
                    }

                    ++irBlockPos;
                    if (irBlockPos == irPartSize)
                    {
                        advanceIrFftBlock (runIr ? bank : nullptr);
                        irBlockPos = 0;
                    }
                }
            }

        private:
            void advanceIrFftBlock (const PreparedIrBank* bank) noexcept
            {
                const int head = irFdlHead;
                const bool needFft = bank != nullptr && (bank->numParts[0] > 1 || bank->numParts[1] > 1);

                for (size_t ch = 0; ch < 2; ++ch)
                {
                    if (needFft)
                    {
                        auto& spec = irFdl[ch][static_cast<size_t> (head)];
                        for (int k = 0; k < irFftSize; ++k)
                        {
                            spec[static_cast<size_t> (2 * k)]     = irXFrame[ch][static_cast<size_t> (k)];
                            spec[static_cast<size_t> (2 * k + 1)] = 0.0f;
                        }
                        fft512 (spec, false);

                        for (size_t slot = 0; slot < 2; ++slot)
                        {
                            const int parts = bank->numParts[slot];
                            if (! bank->hasSlot[slot] || parts <= 1)
                            {
                                irTailOut[slot][ch].fill (0.0f);
                                continue;
                            }
                            irFftScratch.fill (0.0f);
                            for (int p = 1; p < parts; ++p)
                            {
                                const int idx = (head - (p - 1) + irMaxParts) % irMaxParts;
                                const auto& xSpec = irFdl[ch][static_cast<size_t> (idx)];
                                const auto& hSpec = bank->partSpec[slot][ch][static_cast<size_t> (p)];
                                for (int k = 0; k < irFftSize; ++k)
                                {
                                    const size_t re = static_cast<size_t> (2 * k);
                                    const size_t im = re + 1;
                                    irFftScratch[re] += xSpec[re] * hSpec[re] - xSpec[im] * hSpec[im];
                                    irFftScratch[im] += xSpec[re] * hSpec[im] + xSpec[im] * hSpec[re];
                                }
                            }
                            fft512 (irFftScratch, true);
                            for (int r = 0; r < irPartSize; ++r)
                                irTailOut[slot][ch][static_cast<size_t> (r)] = irFftScratch[static_cast<size_t> (2 * (irPartSize + r))];
                        }
                    }
                    else
                    {
                        irTailOut[0][ch].fill (0.0f);
                        irTailOut[1][ch].fill (0.0f);
                    }

                    // Shift upper 256 samples to lower half for next overlap-save frame & direct FIR window.
                    for (int k = 0; k < irPartSize; ++k)
                        irXFrame[ch][static_cast<size_t> (k)] = irXFrame[ch][static_cast<size_t> (irPartSize + k)];
                }

                irFdlHead = (head + 1) % irMaxParts;
            }
            float runAmpCore (float x, int mode, float drive, size_t ch) noexcept
            {
                if (mode == 0)
                {
                    // Clean: high-headroom single triode stage with warm compression at high drive
                    const float g1 = 1.0f + drive * 3.4f;
                    float s = triodeShape (x * g1, 0.05f, 0.14f);
                    s = stage1Dc[ch].run (s);
                    // Calibrated makeup so clean output sits naturally around unity
                    return s / (0.85f + 0.55f * drive);
                }
                if (mode == 1)
                {
                    // Edge: touch-sensitive dual-stage british/tweed crunch
                    const float g1 = 1.4f + drive * 4.8f;
                    const float g2 = 1.1f + drive * 2.2f;
                    float s = triodeShape (x * g1, 0.10f, 0.24f);
                    s = stage1Dc[ch].run (s);
                    s = triodeShape (s * g2, -0.06f, 0.18f);
                    s = stage2Dc[ch].run (s);
                    return s * 0.72f;
                }
                // Driven: saturated dual-triode + power-amp soft compression
                const float g1 = 2.2f + drive * 7.5f;
                const float g2 = 1.6f + drive * 3.8f;
                float s = triodeShape (x * g1, 0.14f, 0.30f);
                s = stage1Dc[ch].run (s);
                s = triodeShape (s * g2, -0.10f, 0.26f);
                s = stage2Dc[ch].run (s);
                s = std::tanh (s * 1.35f) * 0.62f;
                return s;
            }

            void updatePreFilters (int mode, bool useOs) noexcept
            {
                if (mode == cachedMode)
                    return;
                cachedMode = mode;

                const double osRate = useOs ? sampleRate * 4.0 : sampleRate;
                const double hpfHz = mode == 2 ? 115.0 : (mode == 1 ? 88.0 : 65.0);
                const double midHz = mode == 2 ? 1350.0 : (mode == 1 ? 780.0 : 900.0);
                const double midDb = mode == 2 ? 4.5 : (mode == 1 ? 2.5 : 0.0);
                const double nyqSafe = sampleRate * 0.45;

                for (size_t c = 0; c < 2; ++c)
                {
                    preHpf[c].highPass (sampleRate, std::min (hpfHz, nyqSafe), 0.7071);
                    preMid[c].peak (sampleRate, std::min (midHz, nyqSafe), 0.9, midDb);
                    stage1Dc[c].prepare (osRate, 18.0);
                    stage2Dc[c].prepare (osRate, 18.0);
                    postDc[c].prepare (sampleRate, 15.0);
                }
            }

            void updateToneStack() noexcept
            {
                const float bass = std::clamp (param (bassIndex), 0.0f, 10.0f);
                const float mid = std::clamp (param (midIndex), 0.0f, 10.0f);
                const float treble = std::clamp (param (trebleIndex), 0.0f, 10.0f);
                const float pres = std::clamp (param (presenceIndex), 0.0f, 10.0f);

                if (bass == cachedBass && mid == cachedMid && treble == cachedTreble && pres == cachedPres)
                    return;
                cachedBass = bass;
                cachedMid = mid;
                cachedTreble = treble;
                cachedPres = pres;

                const double nyqSafe = sampleRate * 0.45;
                // Center 5.0 = 0 dB neutral; passive-inspired broad bands
                const double bassDb = (static_cast<double> (bass) - 5.0) * 1.8;      // -9 .. +9 dB
                const double midDb = (static_cast<double> (mid) - 5.0) * 1.8;        // -9 .. +9 dB
                const double trebleDb = (static_cast<double> (treble) - 5.0) * 2.0;  // -10 .. +10 dB
                const double presDb = (static_cast<double> (pres) - 5.0) * 1.2;      // -6 .. +6 dB

                for (size_t c = 0; c < 2; ++c)
                {
                    toneStack[c][0].lowShelf  (sampleRate, std::min (115.0, nyqSafe), bassDb);
                    toneStack[c][1].peak      (sampleRate, std::min (580.0, nyqSafe), 0.85, midDb);
                    toneStack[c][2].highShelf (sampleRate, std::min (2600.0, nyqSafe), trebleDb);
                    toneStack[c][3].peak      (sampleRate, std::min (4200.0, nyqSafe), 1.1, presDb);
                }
            }

            void updateCabinet (int cabModel) noexcept
            {
                if (cabModel == cachedCab)
                    return;
                cachedCab = cabModel;

                struct CabProfile
                {
                    double hpfHz, resHz, resQ, resDb, notchHz, notchQ, notchDb, biteHz, biteQ, biteDb, lpfHz, lpfQ;
                };

                static constexpr std::array<CabProfile, 4> profiles {{
                    // 0: 1x12 Open (chiming combo, warm low-mid thump)
                    { 85.0, 125.0, 1.3,  3.5,  950.0, 1.4, -3.5, 2200.0, 1.2, 2.5, 5300.0, 0.85 },
                    // 1: 2x12 Tweed (woody midrange bark, smooth top)
                    { 76.0, 108.0, 1.2,  3.0, 3600.0, 1.8, -3.5, 1600.0, 1.1, 3.5, 4800.0, 0.90 },
                    // 2: 4x12 Vintage (big closed-back punch + classic upper-mid cut)
                    { 68.0, 100.0, 1.4,  4.5,  460.0, 1.3, -4.5, 2500.0, 1.3, 4.0, 5050.0, 1.00 },
                    // 3: 4x12 Tight (focused low end + crisp modern presence)
                    { 94.0, 118.0, 1.4,  3.0,  620.0, 1.4, -4.0, 3050.0, 1.3, 3.5, 5700.0, 0.92 }
                }};

                const auto& p = profiles[static_cast<size_t> (std::clamp (cabModel, 0, 3))];
                const double nyqSafe = sampleRate * 0.44;

                for (size_t c = 0; c < 2; ++c)
                {
                    cabFilters[c][0].highPass (sampleRate, std::min (p.hpfHz, nyqSafe), 0.78);
                    cabFilters[c][1].peak     (sampleRate, std::min (p.resHz, nyqSafe), p.resQ, p.resDb);
                    cabFilters[c][2].peak     (sampleRate, std::min (p.notchHz, nyqSafe), p.notchQ, p.notchDb);
                    cabFilters[c][3].peak     (sampleRate, std::min (p.biteHz, nyqSafe), p.biteQ, p.biteDb);
                    cabFilters[c][4].lowPass  (sampleRate, std::min (p.lpfHz, nyqSafe), p.lpfQ);
                    cabFilters[c][5].lowPass  (sampleRate, std::min (p.lpfHz * 1.12, nyqSafe), 0.72);
                }
            }

            double sampleRate = 48000.0;
            bool lastOversample = true;
            int cachedMode = -1;
            int cachedCab = -1;
            float cachedBass = -1.0e6f, cachedMid = -1.0e6f, cachedTreble = -1.0e6f, cachedPres = -1.0e6f;

            std::array<detail::Oversampler4, 2> oversamplers {};
            std::array<detail::Biquad, 2> preHpf {};
            std::array<detail::Biquad, 2> preMid {};
            std::array<DcBlocker, 2> stage1Dc {};
            std::array<DcBlocker, 2> stage2Dc {};
            std::array<DcBlocker, 2> postDc {};
            std::array<std::array<detail::Biquad, 4>, 2> toneStack {};
            std::array<std::array<detail::Biquad, 6>, 2> cabFilters {};

            detail::Glide inGlide {};
            detail::Glide driveGlide {};
            detail::Glide outGlide {};
            detail::Glide cabMixGlide {};
            detail::Glide irModeGlide {};
            detail::Glide irBlendGlide {};
            detail::Glide irTrimGlide {};

            // Zero-allocation partitioned User IR A/B convolver state (ADR-0159)
            std::array<std::array<float, irFftSize>, 2> irXFrame {};
            std::array<std::array<std::array<float, irFftSize * 2>, irMaxParts>, 2> irFdl {};
            std::array<std::array<std::array<float, irPartSize>, 2>, 2> irTailOut {};
            std::array<float, irFftSize * 2> irFftScratch {};
            int irBlockPos = 0;
            int irFdlHead = 0;

            std::mutex irPublishMutex;
            std::vector<std::shared_ptr<const PreparedIrBank>> ownedBanks;
            std::atomic<const PreparedIrBank*> activeBank { nullptr };
            std::atomic<const PreparedIrBank*> audioAckBank { nullptr };
        };
    }

    std::shared_ptr<const PreparedIrBank> prepareUserIrPair (const RawIr& slotA,
                                                             const RawIr& slotB,
                                                             double targetSampleRate,
                                                             bool autoAlign)
    {
        auto bank = std::make_shared<PreparedIrBank>();
        const double sr = std::max (8000.0, targetSampleRate);
        bank->info.sampleRate = sr;

        std::vector<float> aL = resampleIrChannel (slotA.left, slotA.sampleRate, sr);
        std::vector<float> aR = slotA.right.empty() ? aL : resampleIrChannel (slotA.right, slotA.sampleRate, sr);
        std::vector<float> bL = resampleIrChannel (slotB.left, slotB.sampleRate, sr);
        std::vector<float> bR = slotB.right.empty() ? bL : resampleIrChannel (slotB.right, slotB.sampleRate, sr);

        int lag = 0;
        if (autoAlign && ! aL.empty() && ! bL.empty())
        {
            lag = measureAlignmentLag (aL, aR, bL, bR);
            if (lag != 0)
            {
                bL = shiftChannel (bL, lag);
                bR = shiftChannel (bR, lag);
            }
        }

        populateSlot (*bank, 0, aL, aR);
        populateSlot (*bank, 1, bL, bR);

        bank->info.hasA = bank->hasSlot[0];
        bank->info.hasB = bank->hasSlot[1];
        bank->info.lengthA = static_cast<int> (std::min<size_t> (aL.size(), static_cast<size_t> (maxIrSamples)));
        bank->info.lengthB = static_cast<int> (std::min<size_t> (bL.size(), static_cast<size_t> (maxIrSamples)));
        bank->info.alignmentShiftSamples = lag;
        return bank;
    }

    IrBankInfo bankInfo (const PreparedIrBank* bank) noexcept
    {
        return bank != nullptr ? bank->info : IrBankInfo {};
    }

    void setUserIrBank (Effect& fx, std::shared_ptr<const PreparedIrBank> bank)
    {
        if (fx.type() != EffectType::mrAmp)
            return;
        if (auto* amp = dynamic_cast<MrAmp*> (&fx))
            amp->installIrBank (std::move (bank));
    }

    IrBankInfo installedBankInfo (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrAmp)
            return {};
        if (const auto* amp = dynamic_cast<const MrAmp*> (&fx))
            return amp->currentBankInfo();
        return {};
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "mode",       "Voicing",         "",   0.0f,   2.0f,  1.0f, false, false, "Clean|Edge|Driven" },
            ParamSpec { "inputDb",    "Input",           "dB", -18.0f, 18.0f, 0.0f },
            ParamSpec { "drive",      "Drive",           "%",  0.0f,   1.0f,  0.45f },
            ParamSpec { "bass",       "Bass",            "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "mid",        "Mid",             "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "treble",     "Treble",          "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "presence",   "Presence",        "",   0.0f,  10.0f,  5.0f },
            ParamSpec { "cabModel",   "Cabinet",         "",   0.0f,   3.0f,  0.0f, false, false,
                        "1x12 Open|2x12 Tweed|4x12 Vintage|4x12 Tight" },
            ParamSpec { "cabBypass",  "Cab bypass",      "",   0.0f,   1.0f,  0.0f, false, true },
            ParamSpec { "oversample", "4x oversampling", "",   0.0f,   1.0f,  1.0f, false, true },
            ParamSpec { "outputDb",   "Output",          "dB", -24.0f, 12.0f, 0.0f },
            ParamSpec { "cabMode",    "Cab mode",        "",   0.0f,   1.0f,  0.0f, false, false, "Built-in|User IR A/B" },
            ParamSpec { "irBlend",    "IR A/B blend",    "%",  0.0f,   1.0f,  0.5f },
            ParamSpec { "irAlign",    "IR align",        "",   0.0f,   1.0f,  1.0f, false, true },
            ParamSpec { "irTrimDb",   "IR trim",         "dB", -18.0f, 18.0f, 0.0f }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrAmp>();
    }
}
