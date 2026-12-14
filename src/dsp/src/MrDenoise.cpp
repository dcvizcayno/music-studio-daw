#include <ms/dsp/MrDenoise.h>
#include <ms/dsp/Spectrum.h>

#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

namespace ms::dsp::mrDenoise
{
    namespace
    {
        constexpr double twoPi = 2.0 * std::numbers::pi;
        constexpr float minFloorDb = -100.0f;

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float magToDb (float m) noexcept
        {
            return m > 1.0e-6f ? 20.0f * std::log10 (m) : minFloorDb;
        }

        // Maps display band 0..31 logarithmically across 40 Hz .. min(18 kHz, 0.45*sr)
        [[nodiscard]] inline float bandFreqHz (int band, double sr) noexcept
        {
            const double low = 40.0;
            const double high = std::min (18000.0, sr * 0.45);
            const double t = static_cast<double> (band) / static_cast<double> (displayBands - 1);
            return static_cast<float> (low * std::pow (high / low, t));
        }

        class MrDenoiseEffect final : public Effect
        {
        public:
            MrDenoiseEffect() : Effect (EffectType::mrDenoise)
            {
                for (int i = 0; i < fftSize; ++i)
                {
                    const double h = 0.5 * (1.0 - std::cos (twoPi * static_cast<double> (i) / static_cast<double> (fftSize)));
                    sqrtHann[static_cast<size_t> (i)] = static_cast<float> (std::sqrt (std::max (0.0, h)));
                }
                for (auto& a : pubLiveDb) a.store (minFloorDb, std::memory_order_relaxed);
                for (auto& a : pubProfDb) a.store (minFloorDb, std::memory_order_relaxed);
                for (auto& a : extBandsDb) a.store (minFloorDb, std::memory_order_relaxed);
            }

            [[nodiscard]] int latencySamples() const noexcept override
            {
                return reportedLatencySamples;
            }

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr >= 22050.0) ? sr : 48000.0;
                srAtomic.store (sampleRate, std::memory_order_relaxed);
                outGlide.prepare (sampleRate, 5.0f);
                fftWorkL.assign (static_cast<size_t> (fftSize) * 2, 0.0f);
                fftWorkR.assign (static_cast<size_t> (fftSize) * 2, 0.0f);
                reset();
            }

            void reset() noexcept override
            {
                inRingL.fill (0.0f);
                inRingR.fill (0.0f);
                olaL.fill (0.0f);
                olaR.fill (0.0f);
                outReadyL.fill (0.0f);
                outReadyR.fill (0.0f);
                smoothedGains.fill (1.0f);
                inWrite = 0;
                hopCounter = 0;
                outRead = 0;
                outGlide.reset();
                avgAttenAtomic.store (0.0f, std::memory_order_relaxed);
                reduction.store (0.0f, std::memory_order_relaxed);
            }

            void requestClear() noexcept
            {
                clearSeq.fetch_add (1, std::memory_order_release);
            }

            [[nodiscard]] std::string saveState() const override
            {
                const bool hasProf = learnedAtomic.load (std::memory_order_acquire);
                const int frames = learnedFramesAtomic.load (std::memory_order_relaxed);
                if (! hasProf || frames <= 0)
                    return {};

                std::ostringstream os;
                os << "mrDenoise:v1:" << static_cast<int> (std::lround (srAtomic.load (std::memory_order_relaxed)))
                   << ":" << frames << ":";
                os << std::fixed << std::setprecision (2);
                for (int b = 0; b < displayBands; ++b)
                {
                    if (b > 0) os << ',';
                    os << pubProfDb[static_cast<size_t> (b)].load (std::memory_order_relaxed);
                }
                return os.str();
            }

            void loadState (std::string_view state) override
            {
                if (state.empty())
                {
                    requestClear();
                    return;
                }
                if (state.rfind ("mrDenoise:v1:", 0) != 0)
                    return;

                std::string rest (state.substr (13));
                const auto p1 = rest.find (':');
                if (p1 == std::string::npos) return;
                const auto p2 = rest.find (':', p1 + 1);
                if (p2 == std::string::npos) return;

                double parsedSr = 48000.0;
                int parsedFrames = 1;
                try
                {
                    parsedSr = std::clamp (std::stod (rest.substr (0, p1)), 22050.0, 192000.0);
                    parsedFrames = std::clamp (std::stoi (rest.substr (p1 + 1, p2 - p1 - 1)), 1, 100000);
                }
                catch (...) { return; }

                std::array<float, displayBands> parsedDb {};
                parsedDb.fill (minFloorDb);
                std::istringstream is (rest.substr (p2 + 1));
                std::string tok;
                int idx = 0;
                while (idx < displayBands && std::getline (is, tok, ','))
                {
                    try
                    {
                        const float v = std::stof (tok);
                        parsedDb[static_cast<size_t> (idx)] = std::isfinite (v) ? std::clamp (v, minFloorDb, 12.0f) : minFloorDb;
                    }
                    catch (...) { return; }
                    ++idx;
                }
                if (idx != displayBands)
                    return;

                for (int b = 0; b < displayBands; ++b)
                {
                    extBandsDb[static_cast<size_t> (b)].store (parsedDb[static_cast<size_t> (b)], std::memory_order_relaxed);
                    pubProfDb[static_cast<size_t> (b)].store (parsedDb[static_cast<size_t> (b)], std::memory_order_relaxed);
                }
                extProfileSr.store (parsedSr, std::memory_order_relaxed);
                extProfileFrames.store (parsedFrames, std::memory_order_relaxed);
                learnedFramesAtomic.store (parsedFrames, std::memory_order_relaxed);
                learnedAtomic.store (true, std::memory_order_release);
                loadSeq.fetch_add (1, std::memory_order_release);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0 || fftWorkL.empty())
                    return;

                syncExternalProfileChanges();

                const float targetOut = dbToGain (std::clamp (param (outputDbIndex), -12.0f, 12.0f));

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float inR = std::isfinite (right[i]) ? right[i] : 0.0f;

                    inRingL[static_cast<size_t> (inWrite)] = inL;
                    inRingR[static_cast<size_t> (inWrite)] = inR;
                    inWrite = (inWrite + 1) & (fftSize - 1);

                    const float outG = outGlide.next (targetOut);
                    left[i]  = outReadyL[static_cast<size_t> (outRead)] * outG;
                    right[i] = outReadyR[static_cast<size_t> (outRead)] * outG;
                    ++outRead;

                    ++hopCounter;
                    if (hopCounter >= hopSize)
                    {
                        hopCounter = 0;
                        processStftFrame();
                        outRead = 0;
                    }
                }
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.learned = learnedAtomic.load (std::memory_order_acquire);
                t.learning = learningAtomic.load (std::memory_order_relaxed);
                t.learnedFrames = learnedFramesAtomic.load (std::memory_order_relaxed);
                t.sampleRate = srAtomic.load (std::memory_order_relaxed);
                t.avgAttenuationDb = avgAttenAtomic.load (std::memory_order_relaxed);
                for (size_t b = 0; b < static_cast<size_t> (displayBands); ++b)
                {
                    t.liveSpectrumDb[b] = pubLiveDb[b].load (std::memory_order_relaxed);
                    t.profileSpectrumDb[b] = pubProfDb[b].load (std::memory_order_relaxed);
                }
                return t;
            }

        private:
            void syncExternalProfileChanges() noexcept
            {
                const auto curClear = clearSeq.load (std::memory_order_acquire);
                if (curClear != seenClearSeq)
                {
                    seenClearSeq = curClear;
                    profileBins.fill (0.0f);
                    learnAccum.fill (0.0f);
                    learnFrames = 0;
                    profileValid = false;
                    wasLearning = false;
                    learnedAtomic.store (false, std::memory_order_release);
                    learnedFramesAtomic.store (0, std::memory_order_relaxed);
                    for (auto& a : pubProfDb) a.store (minFloorDb, std::memory_order_relaxed);
                }

                const auto curLoad = loadSeq.load (std::memory_order_acquire);
                if (curLoad != seenLoadSeq)
                {
                    seenLoadSeq = curLoad;
                    std::array<float, displayBands> bDb {};
                    std::array<float, displayBands> bHz {};
                    const double profSr = extProfileSr.load (std::memory_order_relaxed);
                    for (int b = 0; b < displayBands; ++b)
                    {
                        bDb[static_cast<size_t> (b)] = extBandsDb[static_cast<size_t> (b)].load (std::memory_order_relaxed);
                        bHz[static_cast<size_t> (b)] = bandFreqHz (b, profSr);
                    }
                    // Interpolate 32-band dB floor onto current sampleRate's 513 FFT bins
                    for (int k = 0; k < numBins; ++k)
                    {
                        const float f = static_cast<float> (static_cast<double> (k) * sampleRate / static_cast<double> (fftSize));
                        float db = bDb[0];
                        if (f >= bHz.back())
                            db = bDb.back();
                        else if (f > bHz.front())
                        {
                            for (int b = 0; b < displayBands - 1; ++b)
                            {
                                if (f >= bHz[static_cast<size_t> (b)] && f <= bHz[static_cast<size_t> (b + 1)])
                                {
                                    const float frac = (f - bHz[static_cast<size_t> (b)])
                                                     / std::max (1.0e-3f, bHz[static_cast<size_t> (b + 1)] - bHz[static_cast<size_t> (b)]);
                                    db = bDb[static_cast<size_t> (b)] + (bDb[static_cast<size_t> (b + 1)] - bDb[static_cast<size_t> (b)]) * frac;
                                    break;
                                }
                            }
                        }
                        // Convert normalized dB back to FFT bin magnitude scale (N/4 = 256 for Hann)
                        profileBins[static_cast<size_t> (k)] = dbToGain (db) * (static_cast<float> (fftSize) * 0.25f);
                    }
                    learnFrames = extProfileFrames.load (std::memory_order_relaxed);
                    profileValid = (learnFrames > 0);
                    wasLearning = false;
                }
            }

            void processStftFrame() noexcept
            {
                // 1. Copy windowed frame oldest-first (inWrite points to oldest sample)
                for (int i = 0; i < fftSize; ++i)
                {
                    const int idx = (inWrite + i) & (fftSize - 1);
                    const float w = sqrtHann[static_cast<size_t> (i)];
                    fftWorkL[static_cast<size_t> (i) * 2]     = inRingL[static_cast<size_t> (idx)] * w;
                    fftWorkL[static_cast<size_t> (i) * 2 + 1] = 0.0f;
                    fftWorkR[static_cast<size_t> (i) * 2]     = inRingR[static_cast<size_t> (idx)] * w;
                    fftWorkR[static_cast<size_t> (i) * 2 + 1] = 0.0f;
                }

                spectrum::fft (fftWorkL, fftSize);
                spectrum::fft (fftWorkR, fftSize);

                const bool learningNow = param (learnIndex) >= 0.5f;
                const bool noiseOnly   = param (noiseOnlyIndex) >= 0.5f;
                const float redDb      = std::clamp (param (reductionDbIndex), 0.0f, 24.0f);
                const float sensGain   = dbToGain (std::clamp (param (sensitivityIndex), -12.0f, 12.0f));
                const float smoothAmt  = std::clamp (param (smoothingIndex), 0.0f, 1.0f);

                learningAtomic.store (learningNow, std::memory_order_relaxed);

                // Compute stereo-linked magnitude spectrum
                std::array<float, numBins> mag {};
                float frameEnergy = 0.0f;
                for (int k = 0; k < numBins; ++k)
                {
                    const size_t r = static_cast<size_t> (k) * 2;
                    const float pL = fftWorkL[r] * fftWorkL[r] + fftWorkL[r + 1] * fftWorkL[r + 1];
                    const float pR = fftWorkR[r] * fftWorkR[r] + fftWorkR[r + 1] * fftWorkR[r + 1];
                    const float m = std::sqrt (0.5f * (pL + pR));
                    mag[static_cast<size_t> (k)] = m;
                    frameEnergy += pL + pR;
                }

                // 2. Explicit Learn Noise capture (ignores pure digital silence so stopped transport never corrupts profile)
                if (learningNow && ! wasLearning)
                {
                    learnAccum.fill (0.0f);
                    learnFrames = 0;
                }
                wasLearning = learningNow;

                if (learningNow && frameEnergy > 1.0e-9f)
                {
                    ++learnFrames;
                    const float invF = 1.0f / static_cast<float> (learnFrames);
                    for (int k = 0; k < numBins; ++k)
                    {
                        learnAccum[static_cast<size_t> (k)] += mag[static_cast<size_t> (k)];
                        // Slightly conservative noise floor envelope (1.15x mean catches stationary variance)
                        profileBins[static_cast<size_t> (k)] = learnAccum[static_cast<size_t> (k)] * invF * 1.15f;
                    }
                    profileValid = true;
                    learnedFramesAtomic.store (learnFrames, std::memory_order_relaxed);
                    learnedAtomic.store (true, std::memory_order_release);
                }

                // 3. Compute spectral suppression gains (unity = 1.0 when unlearned, learning, or reductionDb == 0)
                std::array<float, numBins> rawG {};
                if (! profileValid || learningNow || redDb <= 0.01f)
                {
                    rawG.fill (1.0f);
                }
                else
                {
                    const float gFloor = dbToGain (-redDb);
                    for (int k = 0; k < numBins; ++k)
                    {
                        const float thresh = profileBins[static_cast<size_t> (k)] * sensGain;
                        const float m = mag[static_cast<size_t> (k)];
                        if (thresh <= 1.0e-9f)
                        {
                            rawG[static_cast<size_t> (k)] = 1.0f;
                        }
                        else
                        {
                            const float snr = m / thresh;
                            const float wiener = snr > 1.0f ? (1.0f - 1.0f / (snr * snr)) : 0.0f;
                            rawG[static_cast<size_t> (k)] = std::max (gFloor, wiener);
                        }
                    }
                }

                // 4. Frequency smoothing (suppresses musical noise chirps) + temporal smoothing (fast consonant attack)
                const float freqMix = smoothAmt * 0.65f;
                const float atkCoef = 0.72f;                                   // crisp consonant attack (~7 ms)
                const float relCoef = 0.65f - 0.52f * smoothAmt;              // 0.65 (fast) .. 0.13 (velvety smooth)

                float gainSum = 0.0f;
                for (int k = 0; k < numBins; ++k)
                {
                    const float prevB = rawG[static_cast<size_t> (std::max (0, k - 1))];
                    const float curB  = rawG[static_cast<size_t> (k)];
                    const float nextB = rawG[static_cast<size_t> (std::min (numBins - 1, k + 1))];
                    const float fSmoothed = curB * (1.0f - freqMix) + (0.25f * prevB + 0.5f * curB + 0.25f * nextB) * freqMix;

                    float& stG = smoothedGains[static_cast<size_t> (k)];
                    const float c = fSmoothed > stG ? atkCoef : relCoef;
                    stG += (fSmoothed - stG) * c;
                    gainSum += stG;

                    const float applyG = (noiseOnly && profileValid && ! learningNow) ? (1.0f - stG) : stG;

                    const size_t iRe = static_cast<size_t> (k) * 2;
                    fftWorkL[iRe]     *= applyG;
                    fftWorkL[iRe + 1] *= applyG;
                    fftWorkR[iRe]     *= applyG;
                    fftWorkR[iRe + 1] *= applyG;
                    if (k > 0 && k < fftSize / 2)
                    {
                        const size_t mir = static_cast<size_t> (fftSize - k) * 2;
                        fftWorkL[mir]     *= applyG;
                        fftWorkL[mir + 1] *= applyG;
                        fftWorkR[mir]     *= applyG;
                        fftWorkR[mir + 1] *= applyG;
                    }
                }

                const float avgG = gainSum / static_cast<float> (numBins);
                const float attenDb = (! profileValid || learningNow || redDb <= 0.01f) ? 0.0f : std::min (0.0f, magToDb (avgG));
                avgAttenAtomic.store (attenDb, std::memory_order_relaxed);
                reduction.store (attenDb, std::memory_order_relaxed);

                // Publish 32-band live & profile display curves (lock-free relaxed stores)
                const float normScale = 4.0f / static_cast<float> (fftSize);
                for (int b = 0; b < displayBands; ++b)
                {
                    const float hz = bandFreqHz (b, sampleRate);
                    const int bin = std::clamp (static_cast<int> (std::lround (static_cast<double> (hz) * fftSize / sampleRate)), 1, numBins - 1);
                    pubLiveDb[static_cast<size_t> (b)].store (magToDb (mag[static_cast<size_t> (bin)] * normScale), std::memory_order_relaxed);
                    if (profileValid)
                        pubProfDb[static_cast<size_t> (b)].store (magToDb (profileBins[static_cast<size_t> (bin)] * normScale), std::memory_order_relaxed);
                }

                // 5. Inverse FFT via conjugate-forward-conjugate + sqrt-Hann synthesis + exact COLA *0.5
                auto runIfft = [] (std::vector<float>& buf) noexcept
                {
                    for (int k = 0; k < fftSize; ++k)
                        buf[static_cast<size_t> (k) * 2 + 1] = -buf[static_cast<size_t> (k) * 2 + 1];
                    spectrum::fft (buf, fftSize);
                };
                runIfft (fftWorkL);
                runIfft (fftWorkR);

                const float invCola = 0.5f / static_cast<float> (fftSize);   // 1/N for IFFT * 0.5 for 4x-overlap Hann COLA = 2.0
                for (int i = 0; i < fftSize; ++i)
                {
                    const float w = sqrtHann[static_cast<size_t> (i)] * invCola;
                    olaL[static_cast<size_t> (i)] += fftWorkL[static_cast<size_t> (i) * 2] * w;
                    olaR[static_cast<size_t> (i)] += fftWorkR[static_cast<size_t> (i) * 2] * w;
                }

                // Emit completed hop [0..hopSize) and shift OLA accumulator left by hopSize
                for (int i = 0; i < hopSize; ++i)
                {
                    outReadyL[static_cast<size_t> (i)] = olaL[static_cast<size_t> (i)];
                    outReadyR[static_cast<size_t> (i)] = olaR[static_cast<size_t> (i)];
                }
                for (int i = 0; i < fftSize - hopSize; ++i)
                {
                    olaL[static_cast<size_t> (i)] = olaL[static_cast<size_t> (i + hopSize)];
                    olaR[static_cast<size_t> (i)] = olaR[static_cast<size_t> (i + hopSize)];
                }
                for (int i = fftSize - hopSize; i < fftSize; ++i)
                {
                    olaL[static_cast<size_t> (i)] = 0.0f;
                    olaR[static_cast<size_t> (i)] = 0.0f;
                }
            }

            double sampleRate = 48000.0;
            std::array<float, fftSize> sqrtHann {};
            std::array<float, fftSize> inRingL {}, inRingR {};
            std::array<float, fftSize> olaL {}, olaR {};
            std::array<float, hopSize> outReadyL {}, outReadyR {};
            std::vector<float> fftWorkL, fftWorkR;

            std::array<float, numBins> learnAccum {};
            std::array<float, numBins> profileBins {};
            std::array<float, numBins> smoothedGains {};
            int inWrite = 0;
            int hopCounter = 0;
            int outRead = 0;
            int learnFrames = 0;
            bool profileValid = false;
            bool wasLearning = false;
            detail::Glide outGlide;

            // Lock-free UI & serialization bridge
            std::atomic<double> srAtomic { 48000.0 };
            std::atomic<bool> learnedAtomic { false };
            std::atomic<bool> learningAtomic { false };
            std::atomic<int> learnedFramesAtomic { 0 };
            std::atomic<float> avgAttenAtomic { 0.0f };
            std::array<std::atomic<float>, displayBands> pubLiveDb {};
            std::array<std::atomic<float>, displayBands> pubProfDb {};

            // Lock-free loadState / clearProfile mailboxes
            std::atomic<std::uint32_t> clearSeq { 0 };
            std::uint32_t seenClearSeq = 0;
            std::atomic<std::uint32_t> loadSeq { 0 };
            std::uint32_t seenLoadSeq = 0;
            std::atomic<double> extProfileSr { 48000.0 };
            std::atomic<int> extProfileFrames { 0 };
            std::array<std::atomic<float>, displayBands> extBandsDb {};
        };
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "reductionDb", "Reduction",   "dB",   0.0f, 24.0f, 12.0f, false, false },
            ParamSpec { "sensitivity", "Sensitivity", "dB", -12.0f, 12.0f,  0.0f, false, false },
            ParamSpec { "smoothing",   "Smoothing",   "%",    0.0f,  1.0f,  0.45f, false, false },
            ParamSpec { "outputDb",    "Output",      "dB", -12.0f, 12.0f,  0.0f, false, false },
            ParamSpec { "learn",       "Learn Noise", "",     0.0f,  1.0f,  0.0f, false, true  },
            ParamSpec { "noiseOnly",   "Noise Only",  "",     0.0f,  1.0f,  0.0f, false, true  }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrDenoiseEffect>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        const auto* d = dynamic_cast<const MrDenoiseEffect*> (&fx);
        return d != nullptr ? d->telemetry() : Telemetry {};
    }

    void clearProfile (Effect& fx) noexcept
    {
        if (auto* d = dynamic_cast<MrDenoiseEffect*> (&fx))
            d->requestClear();
    }
}
