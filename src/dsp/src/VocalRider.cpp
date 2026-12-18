#include <ms/dsp/VocalRider.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string>

namespace ms::dsp::vocalRider
{
    namespace
    {
        constexpr float kSilenceDb = -96.0f;
        constexpr float kActiveMusicFloorDb = -60.0f;
        constexpr float kPi = 3.14159265358979323846f;
        constexpr size_t kHistoryCapacity = 512;

        [[nodiscard]] inline float safeSample (float x) noexcept
        {
            if (! std::isfinite (x) || std::abs (x) < 1.0e-20f)
                return 0.0f;
            return x;
        }

        [[nodiscard]] inline float linToDb (float lin) noexcept
        {
            if (lin <= 1.584893e-5f) // -96 dBFS
                return kSilenceDb;
            return 20.0f * std::log10 (lin);
        }

        [[nodiscard]] inline float dbToLin (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        /** Simple 1-pole high-pass / low-pass filter for band-limited vocal & breath sensing. */
        struct OnePole
        {
            float a = 0.0f;
            float z = 0.0f;

            void setCutoff (double sr, double hz) noexcept
            {
                const double w = std::clamp (hz / std::max (sr, 8000.0), 1.0e-5, 0.45);
                a = static_cast<float> (std::exp (-2.0 * std::numbers::pi * w));
            }

            void reset() noexcept { z = 0.0f; }

            [[nodiscard]] float lowpass (float x) noexcept
            {
                z = (1.0f - a) * x + a * z;
                if (std::abs (z) < 1.0e-20f)
                    z = 0.0f;
                return z;
            }

            [[nodiscard]] float highpass (float x) noexcept
            {
                return x - lowpass (x);
            }
        };

        [[nodiscard]] float percentile (std::vector<float> vals, float p)
        {
            if (vals.empty())
                return kSilenceDb;
            std::sort (vals.begin(), vals.end());
            const float idx = std::clamp (p, 0.0f, 1.0f) * static_cast<float> (vals.size() - 1);
            const auto lo = static_cast<size_t> (std::floor (idx));
            const auto hi = static_cast<size_t> (std::ceil (idx));
            const float frac = idx - static_cast<float> (lo);
            return vals[lo] * (1.0f - frac) + vals[hi] * frac;
        }

        /** Douglas-Peucker thinning for (timeSec, gainDb) breakpoints. Keeps exact endpoints. */
        void thinRange (const std::vector<GainPoint>& src, size_t first, size_t last,
                        float toleranceDb, std::vector<bool>& keep)
        {
            if (last <= first + 1)
                return;
            const double t0 = src[first].timeSec;
            const double t1 = src[last].timeSec;
            const float g0 = src[first].gainDb;
            const float g1 = src[last].gainDb;
            const double dt = t1 - t0;

            float maxErr = 0.0f;
            size_t split = first;
            for (size_t i = first + 1; i < last; ++i)
            {
                const double u = dt > 1.0e-9 ? (src[i].timeSec - t0) / dt : 0.0;
                const float interp = g0 + static_cast<float> (u) * (g1 - g0);
                const float err = std::abs (src[i].gainDb - interp);
                if (err > maxErr)
                {
                    maxErr = err;
                    split = i;
                }
            }
            if (maxErr > toleranceDb && split > first && split < last)
            {
                keep[split] = true;
                thinRange (src, first, split, toleranceDb, keep);
                thinRange (src, split, last, toleranceDb, keep);
            }
        }

        [[nodiscard]] float sensitivitySlope (float sensitivity01) noexcept
        {
            return 0.25f + 0.75f * std::clamp (sensitivity01, 0.0f, 1.0f);
        }

        // -------------------------------------------------------------------------
        class MrVocalRiderEffect final : public Effect
        {
        public:
            MrVocalRiderEffect() : Effect (EffectType::mrVocalRider)
            {
                const auto& sp = specs();
                for (size_t i = 0; i < sp.size(); ++i)
                    params[i].store (sp[i].defaultValue, std::memory_order_relaxed);
            }

            void prepare (double sr, int /*maximumBlockSize*/) override
            {
                sampleRate = sr > 8000.0 ? sr : 48000.0;
                vocalHp.setCutoff (sampleRate, 180.0);
                vocalLp.setCutoff (sampleRate, 4500.0);
                breathHp.setCutoff (sampleRate, 2800.0);
                musicHp.setCutoff (sampleRate, 120.0);
                musicLp.setCutoff (sampleRate, 5000.0);
                historyHopSamples = std::max (64, static_cast<int> (std::lround (sampleRate * 0.020)));
                reset();
            }

            void reset() noexcept override
            {
                vocalHp.reset();
                vocalLp.reset();
                breathHp.reset();
                musicHp.reset();
                musicLp.reset();
                vocalRmsSq = 0.0f;
                vocalMidSq = 0.0f;
                breathHfSq = 0.0f;
                musicRmsSq = 0.0f;
                zcrEnv = 0.0f;
                prevVocal = 0.0f;
                rtGainDb = 0.0f;
                appliedGainDb = 0.0f;
                appliedLin = 1.0f;
                outputSmoothedDb = 0.0f;
                historyAccumSamples = 0;
                elapsedSec = 0.0;
                lastBeatValid = false;
                pendingDiscontinuity = true;
                reduction.store (0.0f, std::memory_order_relaxed);
                telAppliedDb.store (0.0f, std::memory_order_relaxed);
                telOutputTrimDb.store (0.0f, std::memory_order_relaxed);
                telVocalDb.store (kSilenceDb, std::memory_order_relaxed);
                telOutputDb.store (kSilenceDb, std::memory_order_relaxed);
                telVocalPeakDb.store (kSilenceDb, std::memory_order_relaxed);
                telOutputPeakDb.store (kSilenceDb, std::memory_order_relaxed);
                telMusicDb.store (kSilenceDb, std::memory_order_relaxed);
                telRelDb.store (0.0f, std::memory_order_relaxed);
                telPause.store (true, std::memory_order_relaxed);
                telBreath.store (false, std::memory_order_relaxed);
                telRtActive.store (false, std::memory_order_relaxed);
                telHasSc.store (false, std::memory_order_relaxed);
                telMusicActive.store (false, std::memory_order_relaxed);
            }

            void setTransportBeat (double beat, bool playing) noexcept override
            {
                if (lastBeatValid)
                {
                    if (playing != transportPlaying || beat < transportBeat - 0.01 || beat > transportBeat + 0.5)
                        pendingDiscontinuity = true;
                }
                transportBeat = beat;
                transportPlaying = playing;
                lastBeatValid = true;
            }

            void setMonitor (bool on) noexcept
            {
                monitorEnabled.store (on, std::memory_order_relaxed);
            }

            [[nodiscard]] bool monitor() const noexcept
            {
                return monitorEnabled.load (std::memory_order_relaxed);
            }

            [[nodiscard]] std::string saveState() const override
            {
                if (monitorEnabled.load (std::memory_order_relaxed))
                    return {};
                return "monitor=0";
            }

            void loadState (std::string_view state) override
            {
                if (state.find ("monitor=0") != std::string_view::npos)
                    monitorEnabled.store (false, std::memory_order_relaxed);
                else
                    monitorEnabled.store (true, std::memory_order_relaxed);
            }

            void process (float* left, float* right, int numSamples,
                          const float* sidechainL, const float* sidechainR, double bpm) noexcept override
            {
                if (left == nullptr || numSamples <= 0)
                    return;

                const float rideGainDb = std::clamp (param (rideGainIndex), -12.0f, 12.0f);
                const bool realTime = param (modeIndex) >= 0.5f;
                const float targetDb = std::clamp (param (targetIndex), -18.0f, 12.0f);
                const float maxUpDb = std::clamp (param (maxUpIndex), 0.0f, 12.0f);
                const float maxDownDb = std::clamp (param (maxDownIndex), 0.0f, 12.0f);
                const float sens01 = std::clamp (param (sensitivityIndex) * 0.01f, 0.0f, 1.0f);
                const float smoothMs = std::clamp (param (smoothingIndex), 20.0f, 500.0f);
                const float pauseThreshDb = std::clamp (param (pauseThreshIndex), -60.0f, -24.0f);
                const bool breathGuard = param (breathProtectIndex) >= 0.5f;
                const float outputTrimTargetDb = std::clamp (param (outputDbIndex), -12.0f, 12.0f);
                const float musicSense01 = std::clamp (param (musicSenseIndex) * 0.01f, 0.0f, 1.0f);
                const bool monitorOn = monitorEnabled.load (std::memory_order_relaxed);

                const bool hasSc = sidechainL != nullptr;
                const float slope = sensitivitySlope (sens01);
                const double beatsPerSec = std::max (20.0, std::min (300.0, bpm > 1.0 ? bpm : 120.0)) / 60.0;

                // Fast detector envelopes (30 ms vocal RMS, 90 ms music RMS) + smooth gain follower
                const float envCoefVocal = std::exp (-1.0f / static_cast<float> (std::max (1.0, sampleRate * 0.030)));
                const float envCoefMusic = std::exp (-1.0f / static_cast<float> (std::max (1.0, sampleRate * 0.090)));
                const float rtSmoothCoef = std::exp (-1.0f / static_cast<float> (std::max (1.0, sampleRate * (smoothMs * 0.001))));
                const float curveGlideCoef = std::exp (-1.0f / static_cast<float> (std::max (1.0, sampleRate * 0.010)));

                const float effectiveRideTargetDb = monitorOn ? rideGainDb : 0.0f;

                // Bit-transparent fast path when Written Curve sits at exact 0 dB ride and 0 dB output trim
                if (! realTime && effectiveRideTargetDb == 0.0f && std::abs (appliedGainDb) < 1.0e-5f
                    && outputTrimTargetDb == 0.0f && std::abs (outputSmoothedDb) < 1.0e-5f)
                {
                    appliedGainDb = 0.0f;
                    appliedLin = 1.0f;
                    outputSmoothedDb = 0.0f;
                    // Still track input level and peak lightly for meters and history
                    float sumSq = 0.0f;
                    float peakLin = 0.0f;
                    for (int i = 0; i < numSamples; ++i)
                    {
                        const float l = safeSample (left[i]);
                        const float r = right != nullptr ? safeSample (right[i]) : l;
                        const float m = 0.5f * (l + r);
                        sumSq += m * m;
                        peakLin = std::max (peakLin, std::max (std::abs (l), std::abs (r)));
                    }
                    const float vDb = linToDb (std::sqrt (sumSq / static_cast<float> (numSamples)));
                    const float pkDb = linToDb (peakLin);
                    const bool isPauseNow = vDb < pauseThreshDb;
                    reduction.store (0.0f, std::memory_order_relaxed);
                    telAppliedDb.store (0.0f, std::memory_order_relaxed);
                    telOutputTrimDb.store (0.0f, std::memory_order_relaxed);
                    telVocalDb.store (vDb, std::memory_order_relaxed);
                    telOutputDb.store (vDb, std::memory_order_relaxed);
                    telVocalPeakDb.store (pkDb, std::memory_order_relaxed);
                    telOutputPeakDb.store (pkDb, std::memory_order_relaxed);
                    telMusicDb.store (kSilenceDb, std::memory_order_relaxed);
                    telRelDb.store (0.0f, std::memory_order_relaxed);
                    telPause.store (isPauseNow, std::memory_order_relaxed);
                    telBreath.store (false, std::memory_order_relaxed);
                    telRtActive.store (false, std::memory_order_relaxed);
                    telHasSc.store (hasSc, std::memory_order_relaxed);
                    telMusicActive.store (false, std::memory_order_relaxed);

                    historyAccumSamples += numSamples;
                    elapsedSec += static_cast<double> (numSamples) / sampleRate;
                    if (historyAccumSamples >= historyHopSamples)
                    {
                        historyAccumSamples %= historyHopSamples;
                        pushHistoryPoint (transportBeat, elapsedSec, vDb, vDb, 0.0f, kSilenceDb,
                                          isPauseNow, false, transportPlaying);
                    }
                    if (transportPlaying)
                        transportBeat += (static_cast<double> (numSamples) / sampleRate) * beatsPerSec;
                    return;
                }

                bool lastPause = true;
                bool lastBreath = false;
                bool lastMusicActive = false;
                float lastVocalDb = kSilenceDb;
                float lastMusicDb = kSilenceDb;
                float lastRelDb = 0.0f;
                float inPeakLin = 0.0f;
                float outPeakLin = 0.0f;
                const bool useOutputTrim = (outputTrimTargetDb != 0.0f || std::abs (outputSmoothedDb) >= 1.0e-5f);
                const bool useMusicInterp = (musicSense01 < 0.9999f);

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = safeSample (left[i]);
                    const float inR = right != nullptr ? safeSample (right[i]) : inL;
                    const float mono = 0.5f * (inL + inR);
                    inPeakLin = std::max (inPeakLin, std::max (std::abs (inL), std::abs (inR)));

                    const float vBand = vocalLp.lowpass (vocalHp.highpass (mono));
                    const float vHf = breathHp.highpass (mono);
                    const float zc = ((mono >= 0.0f) != (prevVocal >= 0.0f)) ? 1.0f : 0.0f;
                    prevVocal = mono;

                    vocalRmsSq = envCoefVocal * vocalRmsSq + (1.0f - envCoefVocal) * (mono * mono);
                    vocalMidSq = envCoefVocal * vocalMidSq + (1.0f - envCoefVocal) * (vBand * vBand);
                    breathHfSq = envCoefVocal * breathHfSq + (1.0f - envCoefVocal) * (vHf * vHf);
                    zcrEnv = envCoefVocal * zcrEnv + (1.0f - envCoefVocal) * zc;

                    float musicMono = 0.0f;
                    if (hasSc)
                    {
                        const float scL = safeSample (sidechainL[i]);
                        const float scR = sidechainR != nullptr ? safeSample (sidechainR[i]) : scL;
                        musicMono = musicLp.lowpass (musicHp.highpass (0.5f * (scL + scR)));
                    }
                    musicRmsSq = envCoefMusic * musicRmsSq + (1.0f - envCoefMusic) * (musicMono * musicMono);

                    const float vRms = std::sqrt (std::max (0.0f, vocalRmsSq));
                    const float vMid = std::sqrt (std::max (0.0f, vocalMidSq));
                    const float vHfRms = std::sqrt (std::max (0.0f, breathHfSq));
                    const float mRms = std::sqrt (std::max (0.0f, musicRmsSq));

                    const float vDb = linToDb (std::max (vRms, vMid));
                    const float mDb = hasSc ? linToDb (mRms) : kSilenceDb;
                    const bool musicActive = hasSc && mDb > kActiveMusicFloorDb;
                    const bool isPause = vDb < pauseThreshDb;
                    const float hfRatio = vHfRms / std::max (vMid + 1.0e-6f, 1.0e-5f);
                    const bool isBreath = ! isPause && breathGuard
                                          && ((hfRatio > 0.62f && vDb < -18.0f) || (zcrEnv > 0.19f && vDb < -20.0f));

                    float desiredDb = effectiveRideTargetDb;
                    if (realTime)
                    {
                        if (! monitorOn)
                        {
                            // Idle mode: retain metering & detector state, suspend live gain correction smoothly
                            desiredDb = 0.0f;
                        }
                        else if (isPause)
                        {
                            // Hold negative rides; settle any upward boost back down to 0 dB (never lift a gap)
                            desiredDb = std::min (rtGainDb, 0.0f);
                        }
                        else
                        {
                            float refDb;
                            if (! useMusicInterp)
                            {
                                // Exact legacy expression when musicSense == 100% (neutral default)
                                refDb = musicActive ? (mDb + targetDb) : (-18.0f + targetDb);
                            }
                            else
                            {
                                const float refBase = musicActive ? (-18.0f + (mDb - (-18.0f)) * musicSense01) : -18.0f;
                                refDb = refBase + targetDb;
                            }
                            desiredDb = std::clamp ((refDb - vDb) * slope, -maxDownDb, maxUpDb);
                            if (isBreath)
                                desiredDb = std::min (desiredDb, 0.0f);
                        }
                        rtGainDb = rtSmoothCoef * rtGainDb + (1.0f - rtSmoothCoef) * desiredDb;
                        rtGainDb = std::clamp (rtGainDb, -maxDownDb, maxUpDb);
                        if (isPause && rtGainDb > 0.0f)
                            rtGainDb = std::max (0.0f, rtGainDb * rtSmoothCoef);
                        appliedGainDb = rtGainDb;
                    }
                    else
                    {
                        // Written Curve mode: strictly follow rideGain parameter (never double-apply RT ride)
                        rtGainDb = 0.0f;
                        appliedGainDb = curveGlideCoef * appliedGainDb + (1.0f - curveGlideCoef) * effectiveRideTargetDb;
                    }

                    appliedLin = dbToLin (appliedGainDb);
                    float outL, outR;
                    if (! useOutputTrim)
                    {
                        // Exact legacy multiplication when outputDb == 0 dB (bit-identical parity)
                        outputSmoothedDb = 0.0f;
                        outL = inL * appliedLin;
                        outR = inR * appliedLin;
                    }
                    else
                    {
                        outputSmoothedDb = curveGlideCoef * outputSmoothedDb + (1.0f - curveGlideCoef) * outputTrimTargetDb;
                        if (outputTrimTargetDb == 0.0f && std::abs (outputSmoothedDb) < 1.0e-5f)
                            outputSmoothedDb = 0.0f;
                        const float totalLin = appliedLin * dbToLin (outputSmoothedDb);
                        outL = inL * totalLin;
                        outR = inR * totalLin;
                    }
                    left[i] = outL;
                    if (right != nullptr)
                        right[i] = outR;
                    outPeakLin = std::max (outPeakLin, std::max (std::abs (outL), std::abs (outR)));

                    lastPause = isPause;
                    lastBreath = isBreath;
                    lastMusicActive = musicActive;
                    lastVocalDb = vDb;
                    lastMusicDb = mDb;
                    lastRelDb = musicActive ? (vDb + appliedGainDb - mDb) : (vDb + appliedGainDb);

                    ++historyAccumSamples;
                    if (historyAccumSamples >= historyHopSamples)
                    {
                        historyAccumSamples = 0;
                        const double sampleOffSec = static_cast<double> (i + 1) / sampleRate;
                        const double beatHere = transportPlaying
                                                    ? (transportBeat + sampleOffSec * beatsPerSec)
                                                    : transportBeat;
                        const float outDbHere = std::max (kSilenceDb, vDb + appliedGainDb + outputSmoothedDb);
                        pushHistoryPoint (beatHere, elapsedSec + sampleOffSec, vDb, outDbHere,
                                          appliedGainDb, mDb, isPause, isBreath, transportPlaying);
                    }
                }

                elapsedSec += static_cast<double> (numSamples) / sampleRate;
                if (transportPlaying)
                    transportBeat += (static_cast<double> (numSamples) / sampleRate) * beatsPerSec;

                const float outLevelDb = lastVocalDb <= kSilenceDb + 0.1f
                                             ? kSilenceDb
                                             : std::max (kSilenceDb, lastVocalDb + appliedGainDb + outputSmoothedDb);

                reduction.store (appliedGainDb, std::memory_order_relaxed);
                telAppliedDb.store (appliedGainDb, std::memory_order_relaxed);
                telOutputTrimDb.store (outputSmoothedDb, std::memory_order_relaxed);
                telVocalDb.store (lastVocalDb, std::memory_order_relaxed);
                telOutputDb.store (outLevelDb, std::memory_order_relaxed);
                telVocalPeakDb.store (linToDb (inPeakLin), std::memory_order_relaxed);
                telOutputPeakDb.store (linToDb (outPeakLin), std::memory_order_relaxed);
                telMusicDb.store (lastMusicDb, std::memory_order_relaxed);
                telRelDb.store (lastRelDb, std::memory_order_relaxed);
                telPause.store (lastPause, std::memory_order_relaxed);
                telBreath.store (lastBreath, std::memory_order_relaxed);
                telRtActive.store (realTime, std::memory_order_relaxed);
                telHasSc.store (hasSc, std::memory_order_relaxed);
                telMusicActive.store (lastMusicActive, std::memory_order_relaxed);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                t.appliedGainDb = telAppliedDb.load (std::memory_order_relaxed);
                t.outputTrimDb = telOutputTrimDb.load (std::memory_order_relaxed);
                t.vocalLevelDb = telVocalDb.load (std::memory_order_relaxed);
                t.outputLevelDb = telOutputDb.load (std::memory_order_relaxed);
                t.vocalPeakDb = telVocalPeakDb.load (std::memory_order_relaxed);
                t.outputPeakDb = telOutputPeakDb.load (std::memory_order_relaxed);
                t.musicLevelDb = telMusicDb.load (std::memory_order_relaxed);
                t.relativeDb = telRelDb.load (std::memory_order_relaxed);
                t.holdingPause = telPause.load (std::memory_order_relaxed);
                t.breathGuarded = telBreath.load (std::memory_order_relaxed);
                t.realTimeActive = telRtActive.load (std::memory_order_relaxed);
                t.hasSidechain = telHasSc.load (std::memory_order_relaxed);
                t.musicActive = telMusicActive.load (std::memory_order_relaxed);
                t.monitorEnabled = monitorEnabled.load (std::memory_order_relaxed);
                return t;
            }

            [[nodiscard]] size_t copyHistory (HistoryPoint* dest, size_t maxCount, std::uint64_t& lastSeq) const noexcept
            {
                if (dest == nullptr || maxCount == 0)
                    return 0;
                const std::uint64_t writeSeq = historyWriteSeq.load (std::memory_order_acquire);
                if (writeSeq <= lastSeq)
                    return 0;
                const std::uint64_t available = writeSeq - lastSeq;
                const std::uint64_t capped = std::min<std::uint64_t> (available, std::min<std::uint64_t> (kHistoryCapacity - 1, maxCount));
                const std::uint64_t startSeq = writeSeq - capped;
                size_t copied = 0;
                for (std::uint64_t s = startSeq; s < writeSeq; ++s)
                {
                    const auto& slot = historyRing[static_cast<size_t> (s % kHistoryCapacity)];
                    dest[copied++] = slot;
                }
                lastSeq = writeSeq;
                return copied;
            }

        private:
            void pushHistoryPoint (double beat, double timeSec, float vocalDb, float outDb,
                                   float gainDb, float musicDb, bool isPause, bool isBreath, bool playing) noexcept
            {
                const std::uint64_t seq = historyWriteSeq.load (std::memory_order_relaxed);
                auto& slot = historyRing[static_cast<size_t> (seq % kHistoryCapacity)];
                slot.beat = beat;
                slot.timeSec = timeSec;
                slot.vocalDb = vocalDb;
                slot.outputDb = outDb;
                slot.gainDb = gainDb;
                slot.musicDb = musicDb;
                slot.isPause = isPause;
                slot.isBreath = isBreath;
                slot.playing = playing;
                slot.discontinuity = pendingDiscontinuity;
                pendingDiscontinuity = false;
                historyWriteSeq.store (seq + 1, std::memory_order_release);
            }

            double sampleRate = 48000.0;
            OnePole vocalHp, vocalLp, breathHp, musicHp, musicLp;
            float vocalRmsSq = 0.0f, vocalMidSq = 0.0f, breathHfSq = 0.0f, musicRmsSq = 0.0f;
            float zcrEnv = 0.0f, prevVocal = 0.0f;
            float rtGainDb = 0.0f, appliedGainDb = 0.0f, appliedLin = 1.0f;
            float outputSmoothedDb = 0.0f;

            int historyHopSamples = 960;
            int historyAccumSamples = 0;
            double elapsedSec = 0.0;
            double transportBeat = 0.0;
            bool transportPlaying = false;
            bool lastBeatValid = false;
            bool pendingDiscontinuity = true;

            std::array<HistoryPoint, kHistoryCapacity> historyRing {};
            std::atomic<std::uint64_t> historyWriteSeq { 0 };

            std::atomic<bool> monitorEnabled { true };
            std::atomic<float> telAppliedDb { 0.0f };
            std::atomic<float> telOutputTrimDb { 0.0f };
            std::atomic<float> telVocalDb { kSilenceDb };
            std::atomic<float> telOutputDb { kSilenceDb };
            std::atomic<float> telVocalPeakDb { kSilenceDb };
            std::atomic<float> telOutputPeakDb { kSilenceDb };
            std::atomic<float> telMusicDb { kSilenceDb };
            std::atomic<float> telRelDb { 0.0f };
            std::atomic<bool> telPause { true };
            std::atomic<bool> telBreath { false };
            std::atomic<bool> telRtActive { false };
            std::atomic<bool> telHasSc { false };
            std::atomic<bool> telMusicActive { false };
        };
    }

    // =========================================================================
    // Offline Region & Phrase Analyzer
    // =========================================================================
    AnalysisResult analyzeOffline (const float* vocalL, const float* vocalR, int numSamples,
                                   const float* musicL, const float* musicR, int musicSamples,
                                   double sampleRate, const Settings& rawSettings,
                                   const std::atomic<bool>* cancelFlag)
    {
        AnalysisResult res;
        res.settings = rawSettings;
        res.settings.targetDb = std::clamp (rawSettings.targetDb, -18.0f, 12.0f);
        res.settings.maxUpDb = std::clamp (rawSettings.maxUpDb, 0.0f, 12.0f);
        res.settings.maxDownDb = std::clamp (rawSettings.maxDownDb, 0.0f, 12.0f);
        res.settings.sensitivity = std::clamp (rawSettings.sensitivity, 0.0f, 1.0f);
        res.settings.musicSensitivity = std::clamp (rawSettings.musicSensitivity, 0.0f, 1.0f);
        res.settings.smoothingMs = std::clamp (rawSettings.smoothingMs, 20.0f, 500.0f);
        res.settings.pauseThresholdDb = std::clamp (rawSettings.pauseThresholdDb, -60.0f, -24.0f);
        res.settings.edgeFadeMs = std::clamp (rawSettings.edgeFadeMs, 20.0f, 250.0f);

        if (vocalL == nullptr || numSamples <= 0 || sampleRate <= 8000.0)
            return res;

        res.sampleRate = sampleRate;
        res.regionStartSec = res.settings.regionStartSec;
        res.regionEndSec = res.settings.regionStartSec + static_cast<double> (numSamples) / sampleRate;

        const int hop = std::max (64, static_cast<int> (std::lround (sampleRate * 0.010)));     // 10 ms hop
        const int win = std::max (hop * 2, static_cast<int> (std::lround (sampleRate * 0.030))); // 30 ms window
        const double hopSec = static_cast<double> (hop) / sampleRate;

        // Pre-filter vocal and optional music buffers for vocal-band loudness & breath detection
        std::vector<float> vocalMono (static_cast<size_t> (numSamples));
        std::vector<float> vocalMid (static_cast<size_t> (numSamples));
        std::vector<float> vocalHf (static_cast<size_t> (numSamples));

        OnePole vHp, vLp, bHp;
        vHp.setCutoff (sampleRate, 180.0);
        vLp.setCutoff (sampleRate, 4500.0);
        bHp.setCutoff (sampleRate, 2800.0);

        for (int i = 0; i < numSamples; ++i)
        {
            if ((i & 4095) == 0 && cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
            {
                res.cancelled = true;
                return res;
            }
            const float l = safeSample (vocalL[i]);
            const float r = vocalR != nullptr ? safeSample (vocalR[i]) : l;
            const float m = 0.5f * (l + r);
            vocalMono[static_cast<size_t> (i)] = m;
            vocalMid[static_cast<size_t> (i)] = vLp.lowpass (vHp.highpass (m));
            vocalHf[static_cast<size_t> (i)] = bHp.highpass (m);
        }

        const bool hasMusicBuf = musicL != nullptr && musicSamples > 0;
        std::vector<float> musicBand;
        if (hasMusicBuf)
        {
            musicBand.resize (static_cast<size_t> (numSamples), 0.0f);
            OnePole mHp, mLp;
            mHp.setCutoff (sampleRate, 120.0);
            mLp.setCutoff (sampleRate, 5000.0);
            const int count = std::min (numSamples, musicSamples);
            for (int i = 0; i < count; ++i)
            {
                if ((i & 4095) == 0 && cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                {
                    res.cancelled = true;
                    return res;
                }
                const float l = safeSample (musicL[i]);
                const float r = musicR != nullptr ? safeSample (musicR[i]) : l;
                musicBand[static_cast<size_t> (i)] = mLp.lowpass (mHp.highpass (0.5f * (l + r)));
            }
        }

        // Step 1: Frame-level loudness, HF ratio, ZCR
        const int numFrames = std::max (1, (numSamples + hop - 1) / hop);
        res.frames.resize (static_cast<size_t> (numFrames));
        std::vector<float> hfRatios (static_cast<size_t> (numFrames), 0.0f);
        std::vector<float> zcrs (static_cast<size_t> (numFrames), 0.0f);
        std::vector<float> activeVocalDbs;
        std::vector<float> activeMusicDbs;
        activeVocalDbs.reserve (static_cast<size_t> (numFrames));
        activeMusicDbs.reserve (static_cast<size_t> (numFrames));

        for (int f = 0; f < numFrames; ++f)
        {
            if ((f & 63) == 0 && cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
            {
                res.cancelled = true;
                return res;
            }
            const int center = std::min (numSamples - 1, f * hop + hop / 2);
            const int start = std::max (0, center - win / 2);
            const int end = std::min (numSamples, start + win);
            const int len = std::max (1, end - start);

            double sumFull = 0.0, sumMid = 0.0, sumHf = 0.0, sumMusic = 0.0;
            int crossings = 0;
            for (int i = start; i < end; ++i)
            {
                const float vm = vocalMono[static_cast<size_t> (i)];
                const float vmid = vocalMid[static_cast<size_t> (i)];
                const float vhf = vocalHf[static_cast<size_t> (i)];
                sumFull += static_cast<double> (vm) * vm;
                sumMid += static_cast<double> (vmid) * vmid;
                sumHf += static_cast<double> (vhf) * vhf;
                if (i > start && ((vm >= 0.0f) != (vocalMono[static_cast<size_t> (i - 1)] >= 0.0f)))
                    ++crossings;
                if (hasMusicBuf)
                {
                    const float mb = musicBand[static_cast<size_t> (i)];
                    sumMusic += static_cast<double> (mb) * mb;
                }
            }

            const float rmsFull = static_cast<float> (std::sqrt (sumFull / len));
            const float rmsMid = static_cast<float> (std::sqrt (sumMid / len));
            const float rmsHf = static_cast<float> (std::sqrt (sumHf / len));
            const float vDb = linToDb (std::max (rmsFull, rmsMid));
            const float mDb = hasMusicBuf ? linToDb (static_cast<float> (std::sqrt (sumMusic / len))) : kSilenceDb;

            auto& fr = res.frames[static_cast<size_t> (f)];
            fr.timeSec = res.regionStartSec + static_cast<double> (center) / sampleRate;
            fr.vocalDb = vDb;
            fr.musicDb = mDb;
            fr.isPause = vDb < res.settings.pauseThresholdDb;

            hfRatios[static_cast<size_t> (f)] = rmsHf / std::max (rmsMid + 1.0e-6f, 1.0e-5f);
            zcrs[static_cast<size_t> (f)] = static_cast<float> (crossings) / static_cast<float> (len);

            if (! fr.isPause)
                activeVocalDbs.push_back (vDb);
            if (hasMusicBuf && mDb > kActiveMusicFloorDb)
                activeMusicDbs.push_back (mDb);
        }

        // Determine solo anchor (midrange between P20 and P80 so bimodal quiet-verse / loud-chorus
        // vocals center symmetrically rather than snapping to whichever section has >50% of frames)
        // and whether backing bus actually carries audio (vs silent reference).
        res.hasActiveBacking = activeMusicDbs.size() >= 3 && percentile (activeMusicDbs, 0.5f) > kActiveMusicFloorDb;
        const float medianVocalDb = activeVocalDbs.empty() ? -18.0f : percentile (activeVocalDbs, 0.5f);
        res.soloAnchorDb = activeVocalDbs.empty()
                               ? -18.0f
                               : 0.5f * (percentile (activeVocalDbs, 0.2f) + percentile (activeVocalDbs, 0.8f));

        // Smooth backing reference curve across frames (~180 ms symmetric box) so vocal doesn't chase hi-hat hits
        std::vector<float> smoothMusicDb (static_cast<size_t> (numFrames), kSilenceDb);
        if (res.hasActiveBacking)
        {
            const float fallbackMusic = percentile (activeMusicDbs, 0.5f);
            const int mRad = std::max (1, static_cast<int> (std::lround (0.18 / hopSec)));
            for (int f = 0; f < numFrames; ++f)
            {
                double sum = 0.0;
                int cnt = 0;
                for (int k = std::max (0, f - mRad); k <= std::min (numFrames - 1, f + mRad); ++k)
                {
                    if (res.frames[static_cast<size_t> (k)].musicDb > kActiveMusicFloorDb)
                    {
                        sum += res.frames[static_cast<size_t> (k)].musicDb;
                        ++cnt;
                    }
                }
                smoothMusicDb[static_cast<size_t> (f)] = cnt > 0 ? static_cast<float> (sum / cnt) : fallbackMusic;
            }
        }

        // Step 2: Classify breaths vs voiced frames & compute raw bounded ride gain
        const float slope = sensitivitySlope (res.settings.sensitivity);
        const bool useMusicInterp = (res.settings.musicSensitivity < 0.9999f);
        std::vector<float> rawGainDb (static_cast<size_t> (numFrames), 0.0f);
        float holdGain = 0.0f;

        for (int f = 0; f < numFrames; ++f)
        {
            auto& fr = res.frames[static_cast<size_t> (f)];
            if (fr.isPause)
            {
                fr.isBreath = false;
                fr.isVoiced = false;
                // Hold negative rides; settle any positive boost to 0 dB (zero upward ride in pauses)
                holdGain = std::min (holdGain, 0.0f);
                rawGainDb[static_cast<size_t> (f)] = holdGain;
                continue;
            }

            const float hfr = hfRatios[static_cast<size_t> (f)];
            const float zcr = zcrs[static_cast<size_t> (f)];
            const bool looksLikeBreath = res.settings.breathProtect
                                         && ((hfr > 0.60f && fr.vocalDb < medianVocalDb - 3.5f)
                                             || (zcr > 0.18f && fr.vocalDb < medianVocalDb - 2.5f));
            fr.isBreath = looksLikeBreath;
            fr.isVoiced = ! looksLikeBreath;

            float refDb;
            if (! useMusicInterp)
            {
                // Exact legacy expression when musicSensitivity == 1.0f (neutral default)
                refDb = res.hasActiveBacking
                            ? (smoothMusicDb[static_cast<size_t> (f)] + res.settings.targetDb)
                            : (res.soloAnchorDb + res.settings.targetDb);
            }
            else
            {
                const float baseRef = res.hasActiveBacking
                                          ? (res.soloAnchorDb + (smoothMusicDb[static_cast<size_t> (f)] - res.soloAnchorDb) * res.settings.musicSensitivity)
                                          : res.soloAnchorDb;
                refDb = baseRef + res.settings.targetDb;
            }
            float g = std::clamp ((refDb - fr.vocalDb) * slope, -res.settings.maxDownDb, res.settings.maxUpDb);
            if (fr.isBreath)
                g = std::min (g, 0.0f); // Protect breaths from upward lift

            rawGainDb[static_cast<size_t> (f)] = g;
            holdGain = g;
        }

        // Step 3: Segment voiced frames into Phrases (bridge short < 200 ms consonant dips; require >= 50 ms)
        const int bridgeFrames = std::max (1, static_cast<int> (std::lround (0.20 / hopSec)));
        const int minPhraseFrames = std::max (1, static_cast<int> (std::lround (0.05 / hopSec)));
        std::vector<bool> inPhrase (static_cast<size_t> (numFrames), false);
        for (int f = 0; f < numFrames; ++f)
            inPhrase[static_cast<size_t> (f)] = res.frames[static_cast<size_t> (f)].isVoiced;

        // Bridge short internal pauses inside a single phrase
        int gapStart = -1;
        for (int f = 0; f < numFrames; ++f)
        {
            if (! inPhrase[static_cast<size_t> (f)])
            {
                if (gapStart < 0)
                    gapStart = f;
            }
            else
            {
                if (gapStart > 0 && (f - gapStart) <= bridgeFrames)
                    for (int k = gapStart; k < f; ++k)
                        inPhrase[static_cast<size_t> (k)] = true;
                gapStart = -1;
            }
        }

        // Extract phrase spans
        int phraseId = 1;
        for (int f = 0; f < numFrames; )
        {
            if (! inPhrase[static_cast<size_t> (f)])
            {
                ++f;
                continue;
            }
            int end = f;
            while (end < numFrames && inPhrase[static_cast<size_t> (end)])
                ++end;
            if ((end - f) >= minPhraseFrames)
            {
                Phrase ph;
                ph.id = phraseId++;
                ph.startSec = std::max (res.regionStartSec, res.frames[static_cast<size_t> (f)].timeSec - 0.5 * hopSec);
                ph.endSec = std::min (res.regionEndSec, res.frames[static_cast<size_t> (end - 1)].timeSec + 0.5 * hopSec);
                ph.accepted = true;
                ph.trimDb = 0.0f;
                res.phrases.push_back (ph);
            }
            else
            {
                for (int k = f; k < end; ++k)
                    inPhrase[static_cast<size_t> (k)] = false;
            }
            f = end;
        }

        // Step 4: Bidirectional smoothing (Hann kernel of width smoothingMs), keeping pause frames non-upward
        const int smoothRad = std::max (1, static_cast<int> (std::lround ((res.settings.smoothingMs * 0.0005) / hopSec)));
        std::vector<float> smoothed (static_cast<size_t> (numFrames), 0.0f);
        for (int f = 0; f < numFrames; ++f)
        {
            double wSum = 0.0, gSum = 0.0;
            for (int k = std::max (0, f - smoothRad); k <= std::min (numFrames - 1, f + smoothRad); ++k)
            {
                const float u = static_cast<float> (k - f) / static_cast<float> (smoothRad + 1);
                const double w = 0.5 * (1.0 + std::cos (static_cast<double> (kPi * u)));
                wSum += w;
                gSum += w * rawGainDb[static_cast<size_t> (k)];
            }
            float g = wSum > 0.0 ? static_cast<float> (gSum / wSum) : rawGainDb[static_cast<size_t> (f)];
            g = std::clamp (g, -res.settings.maxDownDb, res.settings.maxUpDb);

            // Strictly guarantee zero upward lift in pause gaps & breath-protected frames
            if (res.frames[static_cast<size_t> (f)].isPause && ! inPhrase[static_cast<size_t> (f)])
                g = std::min (g, 0.0f);
            else if (res.frames[static_cast<size_t> (f)].isBreath)
                g = std::min (g, 0.0f);

            smoothed[static_cast<size_t> (f)] = g;
        }

        // Step 5: Smooth cosine fade-in / fade-out at selection edges (edgeFadeMs)
        const double fadeSec = static_cast<double> (res.settings.edgeFadeMs) * 0.001;
        const double durSec = res.regionEndSec - res.regionStartSec;
        const double effFade = std::min (fadeSec, durSec * 0.25);
        for (int f = 0; f < numFrames; ++f)
        {
            const double tRel = res.frames[static_cast<size_t> (f)].timeSec - res.regionStartSec;
            const double tRem = res.regionEndSec - res.frames[static_cast<size_t> (f)].timeSec;
            float env = 1.0f;
            if (effFade > 1.0e-4)
            {
                if (tRel < effFade)
                    env = std::min (env, 0.5f * (1.0f - std::cos (kPi * static_cast<float> (std::clamp (tRel / effFade, 0.0, 1.0)))));
                if (tRem < effFade)
                    env = std::min (env, 0.5f * (1.0f - std::cos (kPi * static_cast<float> (std::clamp (tRem / effFade, 0.0, 1.0)))));
            }
            res.frames[static_cast<size_t> (f)].gainDb = std::clamp (smoothed[static_cast<size_t> (f)] * env,
                                                                     -res.settings.maxDownDb, res.settings.maxUpDb);
        }

        // Step 6: Compute per-phrase and global summary metrics
        std::vector<float> relBeforeAll, relAfterAll;
        relBeforeAll.reserve (static_cast<size_t> (numFrames));
        relAfterAll.reserve (static_cast<size_t> (numFrames));

        float maxUp = 0.0f, maxDown = 0.0f, maxGapUp = 0.0f;
        for (int f = 0; f < numFrames; ++f)
        {
            const auto& fr = res.frames[static_cast<size_t> (f)];
            maxUp = std::max (maxUp, fr.gainDb);
            maxDown = std::max (maxDown, -fr.gainDb);
            if (fr.isPause && ! inPhrase[static_cast<size_t> (f)])
                maxGapUp = std::max (maxGapUp, fr.gainDb);
            if (fr.isVoiced)
            {
                const float ref = res.hasActiveBacking ? smoothMusicDb[static_cast<size_t> (f)] : 0.0f;
                relBeforeAll.push_back (fr.vocalDb - ref);
                relAfterAll.push_back ((fr.vocalDb + fr.gainDb) - ref);
            }
        }

        for (auto& ph : res.phrases)
        {
            double sumV = 0.0, sumM = 0.0, sumRelB = 0.0, sumRelA = 0.0;
            int cnt = 0;
            float mn = 12.0f, mx = -12.0f;
            for (int f = 0; f < numFrames; ++f)
            {
                const auto& fr = res.frames[static_cast<size_t> (f)];
                if (fr.timeSec < ph.startSec || fr.timeSec > ph.endSec)
                    continue;
                mn = std::min (mn, fr.gainDb);
                mx = std::max (mx, fr.gainDb);
                if (fr.isVoiced)
                {
                    const float ref = res.hasActiveBacking ? smoothMusicDb[static_cast<size_t> (f)] : 0.0f;
                    sumV += fr.vocalDb;
                    sumM += res.hasActiveBacking ? smoothMusicDb[static_cast<size_t> (f)] : kSilenceDb;
                    sumRelB += (fr.vocalDb - ref);
                    sumRelA += (fr.vocalDb + fr.gainDb - ref);
                    ++cnt;
                }
            }
            if (cnt > 0)
            {
                ph.avgVocalDb = static_cast<float> (sumV / cnt);
                ph.avgMusicDb = res.hasActiveBacking ? static_cast<float> (sumM / cnt) : kSilenceDb;
                ph.avgRelDbBefore = static_cast<float> (sumRelB / cnt);
                ph.avgRelDbAfter = static_cast<float> (sumRelA / cnt);
                ph.minGainDb = mn;
                ph.maxGainDb = mx;
            }
            else
            {
                ph.minGainDb = 0.0f;
                ph.maxGainDb = 0.0f;
            }
        }

        if (! relBeforeAll.empty())
        {
            res.voicedRelDbBefore = percentile (relBeforeAll, 0.5f);
            res.voicedRelDbAfter = percentile (relAfterAll, 0.5f);
            res.voicedSpreadBeforeDb = percentile (relBeforeAll, 0.9f) - percentile (relBeforeAll, 0.1f);
            res.voicedSpreadAfterDb = percentile (relAfterAll, 0.9f) - percentile (relAfterAll, 0.1f);
        }
        res.maxUpAppliedDb = maxUp;
        res.maxDownAppliedDb = maxDown;
        res.gapMaxUpwardDb = maxGapUp;
        res.valid = true;
        return res;
    }

    // =========================================================================
    std::vector<GainPoint> buildCurve (const AnalysisResult& result,
                                       const std::vector<bool>* acceptedOverride,
                                       float thinToleranceDb)
    {
        if (! result.valid || result.frames.empty())
            return {};

        const double fadeSec = static_cast<double> (std::clamp (result.settings.edgeFadeMs, 20.0f, 250.0f)) * 0.001;
        const size_t n = result.frames.size();

        bool anyPhraseTrim = false;
        for (const auto& ph : result.phrases)
        {
            if (std::abs (ph.trimDb) > 1.0e-5f)
            {
                anyPhraseTrim = true;
                break;
            }
        }

        // Build per-frame acceptance mask with smooth cosine transition at accepted phrase edges
        std::vector<GainPoint> dense;
        dense.reserve (n + 2);
        dense.push_back ({ result.regionStartSec, 0.0f });

        for (size_t i = 0; i < n; ++i)
        {
            const auto& fr = result.frames[i];
            float weight = 0.0f;
            float trimOffsetDb = 0.0f;

            if (result.phrases.empty())
            {
                weight = 0.0f;
            }
            else
            {
                for (size_t p = 0; p < result.phrases.size(); ++p)
                {
                    const bool acc = (acceptedOverride != nullptr && p < acceptedOverride->size())
                                         ? (*acceptedOverride)[p]
                                         : result.phrases[p].accepted;
                    if (! acc)
                        continue;
                    const double ps = result.phrases[p].startSec;
                    const double pe = result.phrases[p].endSec;
                    float w = 0.0f;
                    if (fr.timeSec >= ps && fr.timeSec <= pe)
                    {
                        w = 1.0f;
                    }
                    else if (fr.timeSec >= ps - fadeSec && fr.timeSec < ps)
                    {
                        const float u = static_cast<float> ((fr.timeSec - (ps - fadeSec)) / std::max (1.0e-4, fadeSec));
                        w = 0.5f * (1.0f - std::cos (kPi * std::clamp (u, 0.0f, 1.0f)));
                    }
                    else if (fr.timeSec > pe && fr.timeSec <= pe + fadeSec)
                    {
                        const float u = static_cast<float> (((pe + fadeSec) - fr.timeSec) / std::max (1.0e-4, fadeSec));
                        w = 0.5f * (1.0f - std::cos (kPi * std::clamp (u, 0.0f, 1.0f)));
                    }

                    if (w > weight)
                    {
                        weight = w;
                        if (anyPhraseTrim)
                            trimOffsetDb = std::clamp (result.phrases[p].trimDb, -12.0f, 12.0f);
                    }
                    if (weight >= 1.0f)
                        break;
                }
            }

            float g = anyPhraseTrim ? ((fr.gainDb + trimOffsetDb) * weight) : (fr.gainDb * weight);
            // Enforce zero upward ride outside voiced phrases / in pause gaps & breath-protected frames
            if (fr.isPause && weight < 0.99f)
                g = std::min (g, 0.0f);
            if (fr.isBreath)
                g = std::min (g, 0.0f);
            g = std::clamp (g, -result.settings.maxDownDb, result.settings.maxUpDb);

            if (fr.timeSec > dense.back().timeSec + 1.0e-6)
                dense.push_back ({ fr.timeSec, g });
        }

        if (result.regionEndSec > dense.back().timeSec + 1.0e-6)
            dense.push_back ({ result.regionEndSec, 0.0f });
        else
            dense.back().gainDb = 0.0f;

        if (dense.size() <= 2 || thinToleranceDb <= 0.0f)
            return dense;

        std::vector<bool> keep (dense.size(), false);
        keep.front() = true;
        keep.back() = true;
        thinRange (dense, 0, dense.size() - 1, thinToleranceDb, keep);

        std::vector<GainPoint> thinned;
        thinned.reserve (dense.size());
        for (size_t i = 0; i < dense.size(); ++i)
            if (keep[i])
                thinned.push_back (dense[i]);
        return thinned;
    }

    std::optional<float> estimateAutoTargetDb (const AnalysisResult& result, float musicSensitivity01)
    {
        if (! result.valid || result.frames.empty())
            return std::nullopt;

        const float mSense = std::clamp (musicSensitivity01, 0.0f, 1.0f);
        std::vector<float> diffs;
        diffs.reserve (result.frames.size());

        for (const auto& fr : result.frames)
        {
            if (! fr.isVoiced || fr.isPause || fr.isBreath)
                continue;
            const bool musicValid = result.hasActiveBacking && fr.musicDb > kActiveMusicFloorDb;
            const float ref = musicValid
                                  ? (result.soloAnchorDb + (fr.musicDb - result.soloAnchorDb) * mSense)
                                  : result.soloAnchorDb;
            diffs.push_back (fr.vocalDb - ref);
        }

        if (diffs.empty())
            return std::nullopt;
        return std::clamp (percentile (std::move (diffs), 0.5f), -18.0f, 12.0f);
    }

    std::optional<float> estimateAutoTargetDb (const std::vector<HistoryPoint>& history,
                                               float pauseThreshDb,
                                               float musicSensitivity01,
                                               bool useKey)
    {
        if (history.empty())
            return std::nullopt;

        const float mSense = std::clamp (musicSensitivity01, 0.0f, 1.0f);
        std::vector<float> diffs;
        diffs.reserve (history.size());

        for (const auto& h : history)
        {
            if (h.isPause || h.isBreath || h.vocalDb < pauseThreshDb)
                continue;
            const bool musicValid = useKey && h.musicDb > kActiveMusicFloorDb;
            const float ref = musicValid
                                  ? (-18.0f + (h.musicDb - (-18.0f)) * mSense)
                                  : -18.0f;
            diffs.push_back (h.vocalDb - ref);
        }

        if (diffs.empty())
            return std::nullopt;
        return std::clamp (percentile (std::move (diffs), 0.5f), -18.0f, 12.0f);
    }

    float evaluateCurveDb (const std::vector<GainPoint>& curve, double timeSec) noexcept
    {
        if (curve.empty())
            return 0.0f;
        if (timeSec <= curve.front().timeSec)
            return curve.front().gainDb;
        if (timeSec >= curve.back().timeSec)
            return curve.back().gainDb;

        auto it = std::lower_bound (curve.begin(), curve.end(), timeSec,
                                    [] (const GainPoint& a, double t) { return a.timeSec < t; });
        if (it == curve.begin())
            return it->gainDb;
        const auto& hi = *it;
        const auto& lo = *(it - 1);
        const double span = hi.timeSec - lo.timeSec;
        if (span <= 1.0e-9)
            return hi.gainDb;
        const float u = static_cast<float> ((timeSec - lo.timeSec) / span);
        return lo.gainDb + u * (hi.gainDb - lo.gainDb);
    }

    void renderPreview (const float* vocalL, const float* vocalR,
                        float* outL, float* outR, int numSamples,
                        double sampleRate, double regionStartSec,
                        const std::vector<GainPoint>& curve) noexcept
    {
        if (vocalL == nullptr || outL == nullptr || numSamples <= 0 || sampleRate <= 0.0)
            return;
        const double invSr = 1.0 / sampleRate;
        for (int i = 0; i < numSamples; ++i)
        {
            const double t = regionStartSec + static_cast<double> (i) * invSr;
            const float g = dbToLin (evaluateCurveDb (curve, t));
            outL[i] = safeSample (vocalL[i]) * g;
            if (outR != nullptr)
                outR[i] = (vocalR != nullptr ? safeSample (vocalR[i]) : safeSample (vocalL[i])) * g;
        }
    }

    // =========================================================================
    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            { "rideGain",      "Ride gain",    "dB",  -12.0f,  12.0f,   0.0f, false, false, nullptr },
            { "mode",          "Mode",         "",      0.0f,   1.0f,   0.0f, false, false, "Written Curve|Real-Time" },
            { "target",        "Target",       "dB",  -18.0f,  12.0f,   0.0f, false, false, nullptr },
            { "maxUp",         "Max up",       "dB",    0.0f,  12.0f,   3.0f, false, false, nullptr },
            { "maxDown",       "Max down",     "dB",    0.0f,  12.0f,   3.0f, false, false, nullptr },
            { "sensitivity",   "Vocal sense",  "%",     0.0f, 100.0f,  65.0f, false, false, nullptr },
            { "smoothing",     "Speed",        "ms",   20.0f, 500.0f, 140.0f, true,  false, nullptr },
            { "pauseThresh",   "Pause hold",   "dB",  -60.0f, -24.0f, -42.0f, false, false, nullptr },
            { "breathProtect", "Breath guard", "",      0.0f,   1.0f,   1.0f, false, true,  nullptr },
            { "outputDb",      "Output",       "dB",  -12.0f,  12.0f,   0.0f, false, false, nullptr },
            { "musicSense",    "Music sense",  "%",     0.0f, 100.0f, 100.0f, false, false, nullptr },
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrVocalRiderEffect>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrVocalRider)
            return {};
        return static_cast<const MrVocalRiderEffect&> (fx).telemetry();
    }

    void setMonitorEnabled (Effect& fx, bool enabled) noexcept
    {
        if (fx.type() != EffectType::mrVocalRider)
            return;
        static_cast<MrVocalRiderEffect&> (fx).setMonitor (enabled);
    }

    bool isMonitorEnabled (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrVocalRider)
            return true;
        return static_cast<const MrVocalRiderEffect&> (fx).monitor();
    }

    size_t readHistory (const Effect& fx, HistoryPoint* dest, size_t maxCount, std::uint64_t& lastSeq) noexcept
    {
        if (fx.type() != EffectType::mrVocalRider)
            return 0;
        return static_cast<const MrVocalRiderEffect&> (fx).copyHistory (dest, maxCount, lastSeq);
    }
}
