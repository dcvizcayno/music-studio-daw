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
        constexpr float silenceDb = -120.0f;
        constexpr int maxAutoWindowFrames = 128;

        [[nodiscard]] inline float dbToGain (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float magToDb (float m) noexcept
        {
            return m > 1.0e-6f ? 20.0f * std::log10 (m) : minFloorDb;
        }

        [[nodiscard]] inline float peakToDb (float p) noexcept
        {
            return p > 1.0e-6f ? std::max (silenceDb, 20.0f * std::log10 (p)) : silenceDb;
        }

        // Maps display band 0..31 logarithmically across 40 Hz .. min(18 kHz, 0.45*sr)
        [[nodiscard]] inline float bandFreqHz (int band, double sr) noexcept
        {
            const double low = 40.0;
            const double high = std::min (18000.0, sr * 0.45);
            const double t = static_cast<double> (band) / static_cast<double> (displayBands - 1);
            return static_cast<float> (low * std::pow (high / low, t));
        }

        [[nodiscard]] inline float computeToneGain (float freqHz,
                                                    bool hissOn,
                                                    float hissDb,
                                                    float hissCutHz,
                                                    float highCutHz,
                                                    float warmPct,
                                                    float colourPct,
                                                    float airDb) noexcept
        {
            float dbSum = 0.0f;
            if (hissOn && hissDb > 0.0f)
            {
                const float frac = std::clamp ((freqHz / std::max (100.0f, hissCutHz) - 0.65f) / 0.70f, 0.0f, 1.0f);
                dbSum -= hissDb * frac;
            }
            if (airDb != 0.0f)
                dbSum += airDb * (freqHz / (freqHz + 5000.0f));
            if (warmPct > 0.0f)
            {
                const float ratio = freqHz / 480.0f;
                dbSum += 0.03f * warmPct / (1.0f + ratio * ratio);
            }
            if (colourPct != 0.0f)
                dbSum += 0.025f * colourPct * std::tanh (std::log (std::max (1.0f, freqHz) / 1400.0f));

            float g = dbSum != 0.0f ? dbToGain (dbSum) : 1.0f;
            if (highCutHz < 21999.0f)
            {
                const double ratio = static_cast<double> (freqHz) / std::max (100.0, static_cast<double> (highCutHz));
                const double r2 = ratio * ratio;
                const double r4 = r2 * r2;
                const double r10 = r4 * r4 * r2;
                g *= static_cast<float> (1.0 / std::sqrt (1.0 + r10));
            }
            return std::clamp (g, 0.0f, 4.0f);
        }

        struct SnapshotPayload
        {
            bool learned = false;
            bool learning = false;
            bool autoWaiting = false;
            bool autoCandidateReady = false;
            bool profileFromAuto = false;
            int learnedFrames = 0;
            int detectionMode = 0;
            double sampleRate = 48000.0;
            double profileDurationSec = 0.0;
            double learningElapsedSec = 0.0;
            float avgAttenuationDb = 0.0f;
            float inPeakDbL = silenceDb;
            float inPeakDbR = silenceDb;
            float outPeakDbL = silenceDb;
            float outPeakDbR = silenceDb;
            std::uint64_t frameCounter = 0;
            std::array<float, numBins> inputMag {};
            std::array<float, numBins> outputMag {};
            std::array<float, numBins> thresholdMag {};
        };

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
                // Initialize v5.1 default values into Effect::params (Effect base only initializes via spec order)
                const auto& sp = specs();
                for (size_t i = 0; i < sp.size(); ++i)
                    setParam (static_cast<int> (i), sp[i].defaultValue);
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
                inGlide.prepare (sampleRate, 5.0f);
                fftWorkL.assign (static_cast<size_t> (fftSize) * 2, 0.0f);
                fftWorkR.assign (static_cast<size_t> (fftSize) * 2, 0.0f);
                autoTargetFrames = std::clamp (static_cast<int> (std::lround (0.55 * sampleRate / static_cast<double> (hopSize))),
                                               16, maxAutoWindowFrames);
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
                inGlide.reset();
                inGlideAtUnity = true;
                blockInPeakL = 0.0f;
                blockInPeakR = 0.0f;
                blockOutPeakL = 0.0f;
                blockOutPeakR = 0.0f;
                hopHadNonFinite = false;
                resetAutoWindow();
                avgAttenAtomic.store (0.0f, std::memory_order_relaxed);
                reduction.store (0.0f, std::memory_order_relaxed);

                // Reset live telemetry spectra/peaks to honest silence while preserving learned profile
                snapSeq.fetch_add (1, std::memory_order_release);
                snap.inputMag.fill (0.0f);
                snap.outputMag.fill (0.0f);
                snap.inPeakDbL = silenceDb;
                snap.inPeakDbR = silenceDb;
                snap.outPeakDbL = silenceDb;
                snap.outPeakDbR = silenceDb;
                snap.avgAttenuationDb = 0.0f;
                snap.sampleRate = sampleRate;
                snapSeq.fetch_add (1, std::memory_order_release);
            }

            void requestClear() const noexcept
            {
                clearSeq.fetch_add (1, std::memory_order_release);
            }

            void requestCancelLearn() const noexcept
            {
                cancelSeq.fetch_add (1, std::memory_order_release);
            }

            void setMode (DetectionMode m) const noexcept
            {
                const int mi = std::clamp (static_cast<int> (m), 0, 2);
                modeAtomic.store (mi, std::memory_order_release);
            }

            [[nodiscard]] DetectionMode mode() const noexcept
            {
                return static_cast<DetectionMode> (std::clamp (modeAtomic.load (std::memory_order_acquire), 0, 2));
            }

            void requestAcceptAuto() const noexcept
            {
                acceptAutoSeq.fetch_add (1, std::memory_order_release);
            }

            void requestDismissAuto() const noexcept
            {
                dismissAutoSeq.fetch_add (1, std::memory_order_release);
            }

            [[nodiscard]] std::string saveState() const override
            {
                const bool hasProf = learnedAtomic.load (std::memory_order_acquire);
                const int frames = learnedFramesAtomic.load (std::memory_order_relaxed);
                const int m = std::clamp (modeAtomic.load (std::memory_order_acquire), 0, 2);

                if (! hasProf || frames <= 0)
                {
                    if (m == 0)
                        return {};
                    return "mrDenoise:v2:m=" + std::to_string (m);
                }

                std::ostringstream os;
                os << "mrDenoise:v1:" << static_cast<int> (std::lround (srAtomic.load (std::memory_order_relaxed)))
                   << ":" << frames << ":";
                os << std::fixed << std::setprecision (2);
                for (int b = 0; b < displayBands; ++b)
                {
                    if (b > 0) os << ',';
                    os << pubProfDb[static_cast<size_t> (b)].load (std::memory_order_relaxed);
                }
                if (m != 0)
                    os << ";v2:m=" << m;
                return os.str();
            }

            void loadState (std::string_view state) override
            {
                if (state.empty())
                {
                    modeAtomic.store (0, std::memory_order_release);
                    requestClear();
                    return;
                }

                if (state.rfind ("mrDenoise:v2:", 0) == 0)
                {
                    int parsedMode = 0;
                    const auto rest = state.substr (13);
                    if (const auto mPos = rest.find ("m="); mPos != std::string_view::npos)
                    {
                        try
                        {
                            parsedMode = std::clamp (std::stoi (std::string (rest.substr (mPos + 2))), 0, 2);
                        }
                        catch (...) { parsedMode = 0; }
                    }
                    modeAtomic.store (parsedMode, std::memory_order_release);
                    requestClear();
                    return;
                }

                if (state.rfind ("mrDenoise:v1:", 0) != 0)
                    return;

                std::string full (state.substr (13));
                int parsedMode = 0;
                if (const auto v2Pos = full.find (";v2:"); v2Pos != std::string::npos)
                {
                    const auto ext = full.substr (v2Pos + 4);
                    if (const auto mPos = ext.find ("m="); mPos != std::string::npos)
                    {
                        try
                        {
                            parsedMode = std::clamp (std::stoi (ext.substr (mPos + 2)), 0, 2);
                        }
                        catch (...) { parsedMode = 0; }
                    }
                    full.resize (v2Pos);
                }

                const auto p1 = full.find (':');
                if (p1 == std::string::npos) return;
                const auto p2 = full.find (':', p1 + 1);
                if (p2 == std::string::npos) return;

                double parsedSr = 48000.0;
                int parsedFrames = 1;
                try
                {
                    parsedSr = std::clamp (std::stod (full.substr (0, p1)), 22050.0, 192000.0);
                    parsedFrames = std::clamp (std::stoi (full.substr (p1 + 1, p2 - p1 - 1)), 1, 100000);
                }
                catch (...) { return; }

                std::array<float, displayBands> parsedDb {};
                parsedDb.fill (minFloorDb);
                std::istringstream is (full.substr (p2 + 1));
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
                modeAtomic.store (parsedMode, std::memory_order_release);
                loadSeq.fetch_add (1, std::memory_order_release);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0 || fftWorkL.empty())
                    return;

                syncExternalProfileChanges();

                const float inTrimDb = std::clamp (param (inputTrimDbIndex), -12.0f, 12.0f);
                const bool noiseOnly = param (noiseOnlyIndex) >= 0.5f;
                const float targetOut = noiseOnly ? 1.0f : dbToGain (std::clamp (param (outputDbIndex), -12.0f, 12.0f));
                const bool useInTrim = (inTrimDb != 0.0f) || (! inGlideAtUnity);
                const float targetIn = (inTrimDb == 0.0f) ? 1.0f : dbToGain (inTrimDb);

                for (int i = 0; i < numSamples; ++i)
                {
                    const bool finL = std::isfinite (left[i]);
                    const bool finR = std::isfinite (right[i]);
                    if (! finL || ! finR)
                        hopHadNonFinite = true;

                    float inL = finL ? left[i] : 0.0f;
                    float inR = finR ? right[i] : 0.0f;

                    if (useInTrim)
                    {
                        const float inG = inGlide.next (targetIn);
                        inL *= inG;
                        inR *= inG;
                        if (inTrimDb == 0.0f && std::abs (inG - 1.0f) < 1.0e-6f)
                            inGlideAtUnity = true;
                        else
                            inGlideAtUnity = false;
                    }

                    blockInPeakL = std::max (blockInPeakL, std::abs (inL));
                    blockInPeakR = std::max (blockInPeakR, std::abs (inR));

                    inRingL[static_cast<size_t> (inWrite)] = inL;
                    inRingR[static_cast<size_t> (inWrite)] = inR;
                    inWrite = (inWrite + 1) & (fftSize - 1);

                    const float outG = outGlide.next (targetOut);
                    const float oL = outReadyL[static_cast<size_t> (outRead)] * outG;
                    const float oR = outReadyR[static_cast<size_t> (outRead)] * outG;
                    left[i] = oL;
                    right[i] = oR;
                    blockOutPeakL = std::max (blockOutPeakL, std::abs (oL));
                    blockOutPeakR = std::max (blockOutPeakR, std::abs (oR));
                    ++outRead;

                    ++hopCounter;
                    if (hopCounter >= hopSize)
                    {
                        hopCounter = 0;
                        processStftFrame();
                        outRead = 0;
                        blockInPeakL = 0.0f;
                        blockInPeakR = 0.0f;
                        blockOutPeakL = 0.0f;
                        blockOutPeakR = 0.0f;
                        hopHadNonFinite = false;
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
                t.detectionMode = mode();
                t.profileDurationSec = t.learned
                    ? (static_cast<double> (t.learnedFrames * hopSize) / std::max (1.0, t.sampleRate))
                    : 0.0;
                for (size_t b = 0; b < static_cast<size_t> (displayBands); ++b)
                {
                    t.liveSpectrumDb[b] = pubLiveDb[b].load (std::memory_order_relaxed);
                    t.profileSpectrumDb[b] = pubProfDb[b].load (std::memory_order_relaxed);
                }

                // Wait-free seqlock read of high-res spectrum + peaks snapshot
                SnapshotPayload copy;
                bool ok = false;
                for (int attempt = 0; attempt < 4; ++attempt)
                {
                    const auto s1 = snapSeq.load (std::memory_order_acquire);
                    if ((s1 & 1u) != 0u)
                        continue;
                    copy = snap;
                    const auto s2 = snapSeq.load (std::memory_order_acquire);
                    if (s1 == s2)
                    {
                        ok = true;
                        break;
                    }
                }
                if (ok)
                {
                    t.autoWaiting = copy.autoWaiting;
                    t.autoCandidateReady = copy.autoCandidateReady;
                    t.profileFromAuto = copy.profileFromAuto;
                    t.learningElapsedSec = copy.learningElapsedSec;
                    t.inPeakDbL = copy.inPeakDbL;
                    t.inPeakDbR = copy.inPeakDbR;
                    t.outPeakDbL = copy.outPeakDbL;
                    t.outPeakDbR = copy.outPeakDbR;
                    t.frameCounter = copy.frameCounter;
                    t.inputMag = copy.inputMag;
                    t.outputMag = copy.outputMag;
                    t.thresholdMag = copy.thresholdMag;
                    if (copy.learned && copy.profileDurationSec > 0.0)
                        t.profileDurationSec = copy.profileDurationSec;
                }
                return t;
            }

        private:
            void resetAutoWindow() noexcept
            {
                autoCandAccum.fill (0.0f);
                autoCandFrames = 0;
                autoCandEnergySum = 0.0f;
                autoBestEnergy = 1.0e30f;
                autoBestBins.fill (0.0f);
                autoBestFrames = 0;
                autoCandidateReady = false;
                autoRunningFloor = 0.0f;
            }

            void publishProfileBands() noexcept
            {
                const float normScale = 4.0f / static_cast<float> (fftSize);
                for (int b = 0; b < displayBands; ++b)
                {
                    if (! profileValid)
                    {
                        pubProfDb[static_cast<size_t> (b)].store (minFloorDb, std::memory_order_relaxed);
                        continue;
                    }
                    const float hz = bandFreqHz (b, sampleRate);
                    const int bin = std::clamp (static_cast<int> (std::lround (static_cast<double> (hz) * fftSize / sampleRate)), 1, numBins - 1);
                    pubProfDb[static_cast<size_t> (b)].store (magToDb (profileBins[static_cast<size_t> (bin)] * normScale), std::memory_order_relaxed);
                }
            }

            void restorePriorProfile() noexcept
            {
                profileBins = priorProfileBins;
                learnFrames = priorLearnFrames;
                profileValid = priorProfileValid;
                profileFromAuto = priorProfileFromAuto;
                learnedAtomic.store (profileValid, std::memory_order_release);
                learnedFramesAtomic.store (learnFrames, std::memory_order_relaxed);
                publishProfileBands();
            }

            void syncExternalProfileChanges() noexcept
            {
                const auto curClear = clearSeq.load (std::memory_order_acquire);
                if (curClear != seenClearSeq)
                {
                    seenClearSeq = curClear;
                    profileBins.fill (0.0f);
                    learnAccum.fill (0.0f);
                    learnFrames = 0;
                    learnElapsedFrames = 0;
                    profileValid = false;
                    profileFromAuto = false;
                    priorProfileValid = false;
                    priorLearnFrames = 0;
                    wasLearning = false;
                    resetAutoWindow();
                    learnedAtomic.store (false, std::memory_order_release);
                    learnedFramesAtomic.store (0, std::memory_order_relaxed);
                    for (auto& a : pubProfDb) a.store (minFloorDb, std::memory_order_relaxed);
                }

                const auto curCancel = cancelSeq.load (std::memory_order_acquire);
                if (curCancel != seenCancelSeq)
                {
                    seenCancelSeq = curCancel;
                    if (wasLearning)
                    {
                        restorePriorProfile();
                        wasLearning = false;
                        learnElapsedFrames = 0;
                        learningAtomic.store (false, std::memory_order_relaxed);
                    }
                }

                const auto curAccept = acceptAutoSeq.load (std::memory_order_acquire);
                if (curAccept != seenAcceptAutoSeq)
                {
                    seenAcceptAutoSeq = curAccept;
                    if (autoCandidateReady && autoBestFrames > 0)
                    {
                        profileBins = autoBestBins;
                        learnFrames = autoBestFrames;
                        profileValid = true;
                        profileFromAuto = true;
                        autoCandidateReady = false;
                        learnedFramesAtomic.store (learnFrames, std::memory_order_relaxed);
                        learnedAtomic.store (true, std::memory_order_release);
                        publishProfileBands();
                    }
                }

                const auto curDismiss = dismissAutoSeq.load (std::memory_order_acquire);
                if (curDismiss != seenDismissAutoSeq)
                {
                    seenDismissAutoSeq = curDismiss;
                    autoCandidateReady = false;
                    autoBestEnergy = 1.0e30f;
                    autoBestFrames = 0;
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
                        profileBins[static_cast<size_t> (k)] = dbToGain (db) * (static_cast<float> (fftSize) * 0.25f);
                    }
                    learnFrames = extProfileFrames.load (std::memory_order_relaxed);
                    profileValid = (learnFrames > 0);
                    profileFromAuto = false;
                    wasLearning = false;
                    autoCandidateReady = false;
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
                const float sensDb     = std::clamp (param (sensitivityIndex), -12.0f, 12.0f);
                const float sensGain   = dbToGain (sensDb);
                const float smoothAmt  = std::clamp (param (smoothingIndex), 0.0f, 1.0f);

                const bool hissOn      = param (hissOnIndex) >= 0.5f;
                const float hissDb     = std::clamp (param (deHissDbIndex), 0.0f, 18.0f);
                const float hissCutHz  = std::clamp (param (hissCutoffIndex), 3000.0f, 16000.0f);
                const float highCutHz  = std::clamp (param (highCutHzIndex), 5000.0f, 22000.0f);
                const float warmPct    = std::clamp (param (warmthIndex), 0.0f, 100.0f);
                const float colourPct  = std::clamp (param (colourIndex), -100.0f, 100.0f);
                const float airDb      = std::clamp (param (airDbIndex), -6.0f, 6.0f);
                const int routeMode    = std::clamp (static_cast<int> (std::lround (param (routeIndex))), 0, 2);
                const bool coreEnabled = param (coreEnableIndex) >= 0.5f;

                std::array<float, numBiasBands> threshBias {};
                std::array<float, numBiasBands> redBias {};
                bool anyThreshBias = false;
                bool anyRedBias = false;
                for (int j = 0; j < numBiasBands; ++j)
                {
                    threshBias[static_cast<size_t> (j)] = std::clamp (param (threshBias0Index + j), -12.0f, 12.0f);
                    redBias[static_cast<size_t> (j)]    = std::clamp (param (redBias0Index + j), -12.0f, 12.0f);
                    if (threshBias[static_cast<size_t> (j)] != 0.0f) anyThreshBias = true;
                    if (redBias[static_cast<size_t> (j)] != 0.0f) anyRedBias = true;
                }

                const bool anyTone = hissOn || (highCutHz < 21999.0f) || (warmPct != 0.0f) || (colourPct != 0.0f) || (airDb != 0.0f);
                const bool extensionsNeutral = (! anyThreshBias) && (! anyRedBias) && (! anyTone)
                                            && (routeMode == 0) && coreEnabled;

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

                // 2. Explicit Learn Noise capture (keeps prior profile safe if canceled or pure silence)
                if (learningNow && ! wasLearning)
                {
                    priorProfileBins = profileBins;
                    priorLearnFrames = learnFrames;
                    priorProfileValid = profileValid;
                    priorProfileFromAuto = profileFromAuto;
                    learnAccum.fill (0.0f);
                    learnFrames = 0;
                    learnElapsedFrames = 0;
                }
                else if (! learningNow && wasLearning)
                {
                    // If user stopped learning after pure silence, keep prior valid profile intact
                    if (learnFrames == 0 && priorProfileValid)
                        restorePriorProfile();
                    learnElapsedFrames = 0;
                }
                wasLearning = learningNow;

                if (learningNow)
                {
                    ++learnElapsedFrames;
                    if (frameEnergy > 1.0e-9f && ! hopHadNonFinite)
                    {
                        ++learnFrames;
                        const float invF = 1.0f / static_cast<float> (learnFrames);
                        for (int k = 0; k < numBins; ++k)
                        {
                            learnAccum[static_cast<size_t> (k)] += mag[static_cast<size_t> (k)];
                            profileBins[static_cast<size_t> (k)] = learnAccum[static_cast<size_t> (k)] * invF * 1.15f;
                        }
                        profileValid = true;
                        profileFromAuto = false;
                        learnedFramesAtomic.store (learnFrames, std::memory_order_relaxed);
                        learnedAtomic.store (true, std::memory_order_release);
                    }
                }

                // 2b. Auto quiet-section estimator (only when DetectionMode::autoDetect and not learning)
                const int curMode = std::clamp (modeAtomic.load (std::memory_order_acquire), 0, 2);
                bool autoWaitingNow = false;
                if (curMode == static_cast<int> (DetectionMode::autoDetect) && ! learningNow)
                {
                    if (curMode != prevMode)
                        resetAutoWindow();

                    const bool usableFrame = (! hopHadNonFinite) && (frameEnergy > 1.0e-8f) && (frameCounterLocal >= 4);
                    if (usableFrame)
                    {
                        if (autoRunningFloor <= 0.0f)
                            autoRunningFloor = frameEnergy;
                        else if (frameEnergy < autoRunningFloor)
                            autoRunningFloor = 0.85f * autoRunningFloor + 0.15f * frameEnergy;
                        else
                            autoRunningFloor = 0.96f * autoRunningFloor + 0.04f * frameEnergy;

                        // Reject transients (> 4x running floor) and sudden jumps (> 3x candidate mean)
                        const float candMean = autoCandFrames > 0 ? (autoCandEnergySum / static_cast<float> (autoCandFrames)) : frameEnergy;
                        const bool steady = (frameEnergy <= autoRunningFloor * 4.0f) && (frameEnergy <= candMean * 3.0f);
                        if (steady)
                        {
                            for (int k = 0; k < numBins; ++k)
                                autoCandAccum[static_cast<size_t> (k)] += mag[static_cast<size_t> (k)];
                            autoCandEnergySum += frameEnergy;
                            ++autoCandFrames;

                            if (autoCandFrames >= autoTargetFrames)
                            {
                                const float avgE = autoCandEnergySum / static_cast<float> (autoCandFrames);
                                if (avgE < autoBestEnergy)
                                {
                                    autoBestEnergy = avgE;
                                    autoBestFrames = autoCandFrames;
                                    const float invF = 1.0f / static_cast<float> (autoCandFrames);
                                    for (int k = 0; k < numBins; ++k)
                                        autoBestBins[static_cast<size_t> (k)] = autoCandAccum[static_cast<size_t> (k)] * invF * 1.15f;

                                    if (! profileValid || profileFromAuto)
                                    {
                                        profileBins = autoBestBins;
                                        learnFrames = autoBestFrames;
                                        profileValid = true;
                                        profileFromAuto = true;
                                        autoCandidateReady = false;
                                        learnedFramesAtomic.store (learnFrames, std::memory_order_relaxed);
                                        learnedAtomic.store (true, std::memory_order_release);
                                        publishProfileBands();
                                    }
                                    else
                                    {
                                        // Explicit acceptance required before replacing an existing Manual/Frozen profile
                                        autoCandidateReady = true;
                                    }
                                }
                                autoCandAccum.fill (0.0f);
                                autoCandEnergySum = 0.0f;
                                autoCandFrames = 0;
                            }
                        }
                        else
                        {
                            // Transient detected: reset candidate accumulation cleanly
                            autoCandAccum.fill (0.0f);
                            autoCandEnergySum = 0.0f;
                            autoCandFrames = 0;
                        }
                    }
                    else
                    {
                        // Dropout / silence / invalid sample: reset candidate accumulation cleanly
                        autoCandAccum.fill (0.0f);
                        autoCandEnergySum = 0.0f;
                        autoCandFrames = 0;
                    }
                    autoWaitingNow = (! profileValid) && (! autoCandidateReady);
                }
                prevMode = curMode;

                // 3. Compute spectral suppression gains & effective threshold curve
                std::array<float, numBins> rawG {};
                std::array<float, numBins> effThresh {};
                const double binToHz = sampleRate / static_cast<double> (fftSize);

                if (extensionsNeutral)
                {
                    // EXACT legacy floating-point path (guarantees bit-identical maxDiff == 0.0f)
                    if (! profileValid || learningNow || redDb <= 0.01f)
                    {
                        rawG.fill (1.0f);
                        if (profileValid)
                            for (int k = 0; k < numBins; ++k)
                                effThresh[static_cast<size_t> (k)] = profileBins[static_cast<size_t> (k)] * sensGain;
                    }
                    else
                    {
                        const float gFloor = dbToGain (-redDb);
                        for (int k = 0; k < numBins; ++k)
                        {
                            const float thresh = profileBins[static_cast<size_t> (k)] * sensGain;
                            effThresh[static_cast<size_t> (k)] = thresh;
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
                }
                else
                {
                    // Extended v5.1 path with 9-point threshold/reduction bias and Denoiser stage enable
                    const bool spectralActive = coreEnabled && profileValid && (! learningNow) && (redDb > 0.01f);
                    for (int k = 0; k < numBins; ++k)
                    {
                        const float fHz = static_cast<float> (static_cast<double> (k) * binToHz);
                        const float tBiasDb = anyThreshBias ? evaluateBiasCurveDb (threshBias, fHz) : 0.0f;
                        const float thresh = profileValid ? (profileBins[static_cast<size_t> (k)] * dbToGain (sensDb + tBiasDb)) : 0.0f;
                        effThresh[static_cast<size_t> (k)] = thresh;

                        if (! spectralActive || thresh <= 1.0e-9f)
                        {
                            rawG[static_cast<size_t> (k)] = 1.0f;
                        }
                        else
                        {
                            const float rBiasDb = anyRedBias ? evaluateBiasCurveDb (redBias, fHz) : 0.0f;
                            const float bandRed = std::clamp (redDb + rBiasDb, 0.0f, 24.0f);
                            const float gFloor = dbToGain (-bandRed);
                            const float m = mag[static_cast<size_t> (k)];
                            const float snr = m / thresh;
                            const float wiener = snr > 1.0f ? (1.0f - 1.0f / (snr * snr)) : 0.0f;
                            rawG[static_cast<size_t> (k)] = std::max (gFloor, wiener);
                        }
                    }
                }

                // 4. Frequency smoothing + temporal smoothing + apply suppression / tone / M-S routing
                const float freqMix = smoothAmt * 0.65f;
                const float atkCoef = 0.72f;
                const float relCoef = 0.65f - 0.52f * smoothAmt;

                float gainSum = 0.0f;
                std::array<float, numBins> outMag {};
                const float outMakeup = noiseOnly ? 1.0f : dbToGain (std::clamp (param (outputDbIndex), -12.0f, 12.0f));

                if (extensionsNeutral)
                {
                    // EXACT legacy inner loop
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
                        outMag[static_cast<size_t> (k)] = mag[static_cast<size_t> (k)] * std::abs (applyG) * outMakeup;
                    }
                }
                else
                {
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

                        const float fHz = static_cast<float> (static_cast<double> (k) * binToHz);
                        const float toneG = anyTone
                            ? computeToneGain (fHz, hissOn, hissDb, hissCutHz, highCutHz, warmPct, colourPct, airDb)
                            : 1.0f;
                        const float fullG = stG * toneG;
                        const float procG = (noiseOnly && ! learningNow) ? (1.0f - fullG) : fullG;
                        const float untouchedG = (noiseOnly && ! learningNow) ? 0.0f : 1.0f;

                        const size_t iRe = static_cast<size_t> (k) * 2;
                        if (routeMode == 0)
                        {
                            fftWorkL[iRe]     *= procG;
                            fftWorkL[iRe + 1] *= procG;
                            fftWorkR[iRe]     *= procG;
                            fftWorkR[iRe + 1] *= procG;
                            if (k > 0 && k < fftSize / 2)
                            {
                                const size_t mir = static_cast<size_t> (fftSize - k) * 2;
                                fftWorkL[mir]     *= procG;
                                fftWorkL[mir + 1] *= procG;
                                fftWorkR[mir]     *= procG;
                                fftWorkR[mir + 1] *= procG;
                            }
                        }
                        else
                        {
                            // Phase-coherent Mid (routeMode==1) or Side (routeMode==2) routing:
                            // M = 0.5*(L+R), S = 0.5*(L-R), L' = gM*M + gS*S, R' = gM*M - gS*S
                            const float gM = (routeMode == 1) ? procG : untouchedG;
                            const float gS = (routeMode == 2) ? procG : untouchedG;
                            const float u = 0.5f * (gM + gS);
                            const float v = 0.5f * (gM - gS);

                            const float lRe = fftWorkL[iRe], lIm = fftWorkL[iRe + 1];
                            const float rRe = fftWorkR[iRe], rIm = fftWorkR[iRe + 1];
                            fftWorkL[iRe]     = u * lRe + v * rRe;
                            fftWorkL[iRe + 1] = u * lIm + v * rIm;
                            fftWorkR[iRe]     = v * lRe + u * rRe;
                            fftWorkR[iRe + 1] = v * lIm + u * rIm;

                            if (k > 0 && k < fftSize / 2)
                            {
                                const size_t mir = static_cast<size_t> (fftSize - k) * 2;
                                const float mlRe = fftWorkL[mir], mlIm = fftWorkL[mir + 1];
                                const float mrRe = fftWorkR[mir], mrIm = fftWorkR[mir + 1];
                                fftWorkL[mir]     = u * mlRe + v * mrRe;
                                fftWorkL[mir + 1] = u * mlIm + v * mrIm;
                                fftWorkR[mir]     = v * mlRe + u * mrRe;
                                fftWorkR[mir + 1] = v * mlIm + u * mrIm;
                            }
                        }

                        const float pOutL = fftWorkL[iRe] * fftWorkL[iRe] + fftWorkL[iRe + 1] * fftWorkL[iRe + 1];
                        const float pOutR = fftWorkR[iRe] * fftWorkR[iRe] + fftWorkR[iRe + 1] * fftWorkR[iRe + 1];
                        outMag[static_cast<size_t> (k)] = std::sqrt (0.5f * (pOutL + pOutR)) * outMakeup;
                    }
                }

                const float avgG = gainSum / static_cast<float> (numBins);
                const float attenDb = (! profileValid || ! coreEnabled || learningNow || redDb <= 0.01f)
                    ? 0.0f
                    : std::min (0.0f, magToDb (avgG));
                avgAttenAtomic.store (attenDb, std::memory_order_relaxed);
                reduction.store (attenDb, std::memory_order_relaxed);

                // Publish legacy 32-band live & profile display curves (lock-free relaxed stores)
                const float normScale = 4.0f / static_cast<float> (fftSize);
                for (int b = 0; b < displayBands; ++b)
                {
                    const float hz = bandFreqHz (b, sampleRate);
                    const int bin = std::clamp (static_cast<int> (std::lround (static_cast<double> (hz) * fftSize / sampleRate)), 1, numBins - 1);
                    pubLiveDb[static_cast<size_t> (b)].store (magToDb (mag[static_cast<size_t> (bin)] * normScale), std::memory_order_relaxed);
                    if (profileValid)
                        pubProfDb[static_cast<size_t> (b)].store (magToDb (profileBins[static_cast<size_t> (bin)] * normScale), std::memory_order_relaxed);
                }

                // Publish wait-free high-res v5.1 spectrum & stereo peak snapshot
                ++frameCounterLocal;
                snapSeq.fetch_add (1, std::memory_order_release);
                snap.learned = profileValid;
                snap.learning = learningNow;
                snap.autoWaiting = autoWaitingNow;
                snap.autoCandidateReady = autoCandidateReady;
                snap.profileFromAuto = profileFromAuto;
                snap.learnedFrames = learnFrames;
                snap.detectionMode = curMode;
                snap.sampleRate = sampleRate;
                snap.profileDurationSec = profileValid
                    ? (static_cast<double> (learnFrames * hopSize) / std::max (1.0, sampleRate))
                    : 0.0;
                snap.learningElapsedSec = learningNow
                    ? (static_cast<double> (learnElapsedFrames * hopSize) / std::max (1.0, sampleRate))
                    : 0.0;
                snap.avgAttenuationDb = attenDb;
                snap.inPeakDbL = peakToDb (blockInPeakL);
                snap.inPeakDbR = peakToDb (blockInPeakR);
                snap.outPeakDbL = peakToDb (blockOutPeakL);
                snap.outPeakDbR = peakToDb (blockOutPeakR);
                snap.frameCounter = frameCounterLocal;
                snap.inputMag = mag;
                snap.outputMag = outMag;
                snap.thresholdMag = effThresh;
                snapSeq.fetch_add (1, std::memory_order_release);

                // 5. Inverse FFT via conjugate-forward-conjugate + sqrt-Hann synthesis + exact COLA *0.5
                auto runIfft = [] (std::vector<float>& buf) noexcept
                {
                    for (int k = 0; k < fftSize; ++k)
                        buf[static_cast<size_t> (k) * 2 + 1] = -buf[static_cast<size_t> (k) * 2 + 1];
                    spectrum::fft (buf, fftSize);
                };
                runIfft (fftWorkL);
                runIfft (fftWorkR);

                const float invCola = 0.5f / static_cast<float> (fftSize);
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
            std::array<float, numBins> priorProfileBins {};
            std::array<float, numBins> smoothedGains {};
            int inWrite = 0;
            int hopCounter = 0;
            int outRead = 0;
            int learnFrames = 0;
            int learnElapsedFrames = 0;
            int priorLearnFrames = 0;
            bool profileValid = false;
            bool profileFromAuto = false;
            bool priorProfileValid = false;
            bool priorProfileFromAuto = false;
            bool wasLearning = false;
            bool inGlideAtUnity = true;
            bool hopHadNonFinite = false;
            float blockInPeakL = 0.0f;
            float blockInPeakR = 0.0f;
            float blockOutPeakL = 0.0f;
            float blockOutPeakR = 0.0f;
            std::uint64_t frameCounterLocal = 0;
            detail::Glide outGlide;
            detail::Glide inGlide;

            // Auto quiet-section estimator state (pre-allocated, zero heap ops)
            int autoTargetFrames = 103;
            int prevMode = 0;
            std::array<float, numBins> autoCandAccum {};
            int autoCandFrames = 0;
            float autoCandEnergySum = 0.0f;
            float autoRunningFloor = 0.0f;
            float autoBestEnergy = 1.0e30f;
            std::array<float, numBins> autoBestBins {};
            int autoBestFrames = 0;
            bool autoCandidateReady = false;

            // Lock-free UI & serialization bridge
            std::atomic<double> srAtomic { 48000.0 };
            std::atomic<bool> learnedAtomic { false };
            std::atomic<bool> learningAtomic { false };
            std::atomic<int> learnedFramesAtomic { 0 };
            mutable std::atomic<int> modeAtomic { 0 };
            std::atomic<float> avgAttenAtomic { 0.0f };
            std::array<std::atomic<float>, displayBands> pubLiveDb {};
            std::array<std::atomic<float>, displayBands> pubProfDb {};

            // Wait-free seqlock telemetry snapshot
            std::atomic<std::uint64_t> snapSeq { 0 };
            SnapshotPayload snap {};

            // Lock-free loadState / clearProfile / cancelLearn / Auto mailboxes
            mutable std::atomic<std::uint32_t> clearSeq { 0 };
            std::uint32_t seenClearSeq = 0;
            mutable std::atomic<std::uint32_t> cancelSeq { 0 };
            std::uint32_t seenCancelSeq = 0;
            mutable std::atomic<std::uint32_t> acceptAutoSeq { 0 };
            std::uint32_t seenAcceptAutoSeq = 0;
            mutable std::atomic<std::uint32_t> dismissAutoSeq { 0 };
            std::uint32_t seenDismissAutoSeq = 0;
            std::atomic<std::uint32_t> loadSeq { 0 };
            std::uint32_t seenLoadSeq = 0;
            std::atomic<double> extProfileSr { 48000.0 };
            std::atomic<int> extProfileFrames { 0 };
            std::array<std::atomic<float>, displayBands> extBandsDb {};
        };
    }

    float evaluateBiasCurveDb (const std::array<float, numBiasBands>& pointsDb, float freqHz) noexcept
    {
        if (freqHz <= biasAnchorsHz.front())
            return pointsDb.front();
        if (freqHz >= biasAnchorsHz.back())
            return pointsDb.back();
        int j = 0;
        while (j < numBiasBands - 2 && freqHz > biasAnchorsHz[static_cast<size_t> (j + 1)])
            ++j;
        const float f0 = biasAnchorsHz[static_cast<size_t> (j)];
        const float f1 = biasAnchorsHz[static_cast<size_t> (j + 1)];
        const float u = std::clamp (std::log (std::max (freqHz, f0) / f0) / std::log (f1 / f0), 0.0f, 1.0f);
        return pointsDb[static_cast<size_t> (j)] * (1.0f - u) + pointsDb[static_cast<size_t> (j + 1)] * u;
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            // Indices 0..5: original Mr Denoise parameters (immutable IDs and order)
            ParamSpec { "reductionDb", "Reduction",   "dB",     0.0f,    24.0f,    12.0f, false, false, nullptr },
            ParamSpec { "sensitivity", "Sensitivity", "dB",   -12.0f,    12.0f,     0.0f, false, false, nullptr },
            ParamSpec { "smoothing",   "Smoothing",   "%",      0.0f,     1.0f,     0.45f, false, false, nullptr },
            ParamSpec { "outputDb",    "Output",      "dB",   -12.0f,    12.0f,     0.0f, false, false, nullptr },
            ParamSpec { "learn",       "Learn Noise", "",       0.0f,     1.0f,     0.0f, false, true,  nullptr },
            ParamSpec { "noiseOnly",   "Noise Only",  "",       0.0f,     1.0f,     0.0f, false, true,  nullptr },

            // Indices 6..15: v5.1 processing extensions (all neutral by default)
            ParamSpec { "in",          "Input trim",  "dB",   -12.0f,    12.0f,     0.0f, false, false, nullptr },
            ParamSpec { "hiss",        "De-hiss",     "dB",     0.0f,    18.0f,     6.0f, false, false, nullptr },
            ParamSpec { "cut",         "Hiss cutoff", "Hz",  3000.0f, 16000.0f,  9000.0f, true,  false, nullptr },
            ParamSpec { "top",         "High cut",    "Hz",  5000.0f, 22000.0f, 22000.0f, true,  false, nullptr },
            ParamSpec { "warm",        "Warmth",      "%",      0.0f,   100.0f,     0.0f, false, false, nullptr },
            ParamSpec { "colour",      "Colour",      "%",   -100.0f,   100.0f,     0.0f, false, false, nullptr },
            ParamSpec { "air",         "Air",         "dB",    -6.0f,     6.0f,     0.0f, false, false, nullptr },
            ParamSpec { "route",       "Processing",  "",       0.0f,     2.0f,     0.0f, false, false, "Stereo|Mid|Side" },
            ParamSpec { "hissOn",      "De-hisser",   "",       0.0f,     1.0f,     0.0f, false, true,  nullptr },
            ParamSpec { "core",        "Denoiser",    "",       0.0f,     1.0f,     1.0f, false, true,  nullptr },

            // Indices 16..24: 9-point Threshold Bias curve (-12..+12 dB, default 0)
            ParamSpec { "bias0",  "Threshold at 50 Hz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias1",  "Threshold at 100 Hz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias2",  "Threshold at 250 Hz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias3",  "Threshold at 500 Hz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias4",  "Threshold at 1 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias5",  "Threshold at 2 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias6",  "Threshold at 4 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias7",  "Threshold at 8 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias8",  "Threshold at 16 kHz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },

            // Indices 25..33: 9-point Reduction Bias curve (-12..+12 dB, default 0)
            ParamSpec { "bias9",  "Reduction at 50 Hz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias10", "Reduction at 100 Hz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias11", "Reduction at 250 Hz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias12", "Reduction at 500 Hz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias13", "Reduction at 1 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias14", "Reduction at 2 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias15", "Reduction at 4 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias16", "Reduction at 8 kHz",   "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr },
            ParamSpec { "bias17", "Reduction at 16 kHz",  "dB", -12.0f, 12.0f, 0.0f, false, false, nullptr }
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

    void clearProfile (const Effect& fx) noexcept
    {
        if (const auto* d = dynamic_cast<const MrDenoiseEffect*> (&fx))
            d->requestClear();
    }

    void cancelLearn (const Effect& fx) noexcept
    {
        if (const auto* d = dynamic_cast<const MrDenoiseEffect*> (&fx))
            d->requestCancelLearn();
    }

    void setDetectionMode (const Effect& fx, DetectionMode m) noexcept
    {
        if (const auto* d = dynamic_cast<const MrDenoiseEffect*> (&fx))
            d->setMode (m);
    }

    DetectionMode detectionMode (const Effect& fx) noexcept
    {
        const auto* d = dynamic_cast<const MrDenoiseEffect*> (&fx);
        return d != nullptr ? d->mode() : DetectionMode::manual;
    }

    void acceptAutoCandidate (const Effect& fx) noexcept
    {
        if (const auto* d = dynamic_cast<const MrDenoiseEffect*> (&fx))
            d->requestAcceptAuto();
    }

    void dismissAutoCandidate (const Effect& fx) noexcept
    {
        if (const auto* d = dynamic_cast<const MrDenoiseEffect*> (&fx))
            d->requestDismissAuto();
    }
}
