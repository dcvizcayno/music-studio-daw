#include <ms/dsp/ControlRoom.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ms::dsp
{
    namespace
    {
        float dbToLin (float db) noexcept
        {
            if (db <= -59.9f)
                return 0.0f;
            return std::pow (10.0f, db * 0.05f);
        }

        void makeLowShelf (double sr, double freqHz, double gainDb,
                           double& b0, double& b1, double& b2, double& a1, double& a2) noexcept
        {
            if (std::abs (gainDb) < 1.0e-4)
            {
                b0 = 1.0; b1 = b2 = a1 = a2 = 0.0;
                return;
            }
            const double A = std::pow (10.0, gainDb / 40.0);
            const double f = std::clamp (freqHz, 20.0, sr * 0.45);
            const double w0 = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w0);
            const double s = std::sin (w0);
            const double alpha = s / std::sqrt (2.0);
            const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

            const double a0 = (A + 1.0) + (A - 1.0) * c + twoSqrtAAlpha;
            b0 = (A * ((A + 1.0) - (A - 1.0) * c + twoSqrtAAlpha)) / a0;
            b1 = (2.0 * A * ((A - 1.0) - (A + 1.0) * c)) / a0;
            b2 = (A * ((A + 1.0) - (A - 1.0) * c - twoSqrtAAlpha)) / a0;
            a1 = (-2.0 * ((A - 1.0) + (A + 1.0) * c)) / a0;
            a2 = ((A + 1.0) + (A - 1.0) * c - twoSqrtAAlpha) / a0;
        }

        void makeHighShelf (double sr, double freqHz, double gainDb,
                            double& b0, double& b1, double& b2, double& a1, double& a2) noexcept
        {
            if (std::abs (gainDb) < 1.0e-4)
            {
                b0 = 1.0; b1 = b2 = a1 = a2 = 0.0;
                return;
            }
            const double A = std::pow (10.0, gainDb / 40.0);
            const double f = std::clamp (freqHz, 200.0, sr * 0.45);
            const double w0 = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w0);
            const double s = std::sin (w0);
            const double alpha = s / std::sqrt (2.0);
            const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

            const double a0 = (A + 1.0) - (A - 1.0) * c + twoSqrtAAlpha;
            b0 = (A * ((A + 1.0) + (A - 1.0) * c + twoSqrtAAlpha)) / a0;
            b1 = (-2.0 * A * ((A - 1.0) + (A + 1.0) * c)) / a0;
            b2 = (A * ((A + 1.0) + (A - 1.0) * c - twoSqrtAAlpha)) / a0;
            a1 = (2.0 * ((A - 1.0) - (A + 1.0) * c)) / a0;
            a2 = ((A + 1.0) - (A - 1.0) * c - twoSqrtAAlpha) / a0;
        }

        void makePeaking (double sr, double freqHz, double q, double gainDb,
                          double& b0, double& b1, double& b2, double& a1, double& a2) noexcept
        {
            if (std::abs (gainDb) < 1.0e-4)
            {
                b0 = 1.0; b1 = b2 = a1 = a2 = 0.0;
                return;
            }
            const double A = std::pow (10.0, gainDb / 40.0);
            const double f = std::clamp (freqHz, 40.0, sr * 0.45);
            const double w0 = 2.0 * std::numbers::pi * f / sr;
            const double c = std::cos (w0);
            const double s = std::sin (w0);
            const double alpha = s / (2.0 * std::clamp (q, 0.3, 10.0));

            const double a0 = 1.0 + alpha / A;
            b0 = (1.0 + alpha * A) / a0;
            b1 = (-2.0 * c) / a0;
            b2 = (1.0 - alpha * A) / a0;
            a1 = (-2.0 * c) / a0;
            a2 = (1.0 - alpha / A) / a0;
        }
    }

    void ControlRoom::Biquad::processSample (float& l, float& r) noexcept
    {
        const double xl = static_cast<double> (l);
        const double yl = b0 * xl + z1L;
        z1L = b1 * xl - a1 * yl + z2L;
        z2L = b2 * xl - a2 * yl;
        l = static_cast<float> (yl);

        const double xr = static_cast<double> (r);
        const double yr = b0 * xr + z1R;
        z1R = b1 * xr - a1 * yr + z2R;
        z2R = b2 * xr - a2 * yr;
        r = static_cast<float> (yr);
    }

    ControlRoom::ControlRoom() noexcept
    {
        aSpeakerPair[0].store (0, std::memory_order_relaxed);
        aSpeakerPair[1].store (1, std::memory_order_relaxed);
        aSpeakerPair[2].store (2, std::memory_order_relaxed);
        for (auto& t : aSpeakerTrimDb)
            t.store (0.0f, std::memory_order_relaxed);
    }

    void ControlRoom::prepare (double sr) noexcept
    {
        sampleRate = std::max (8000.0, sr);
        // ~6 ms one-pole smoothing for click-free Dim, Mute, Mono, Room-EQ bypass & Speaker trims.
        smoothAlpha = static_cast<float> (1.0 - std::exp (-1.0 / (0.006 * sampleRate)));
        cachedLowHz = -1.0f;
        reset();
    }

    void ControlRoom::reset() noexcept
    {
        lowShelf.reset();
        midBell.reset();
        highShelf.reset();
        curMonitorGain = 1.0f;
        curMonoMix = 0.0f;
        curEqMix = 0.0f;
        curCueGain = 1.0f;
        prevEffectivePair = 0;
    }

    void ControlRoom::setState (const ControlRoomState& s) noexcept
    {
        aEnabled.store (s.enabled, std::memory_order_relaxed);
        aMonitorLevelDb.store (std::clamp (s.monitorLevelDb, -60.0f, 6.0f), std::memory_order_relaxed);
        aDim.store (s.dim, std::memory_order_relaxed);
        aDimDb.store (std::clamp (s.dimDb, -30.0f, -6.0f), std::memory_order_relaxed);
        aMute.store (s.mute, std::memory_order_relaxed);
        aMono.store (s.mono, std::memory_order_relaxed);
        aSwapLR.store (s.swapLR, std::memory_order_relaxed);
        aInvertLeft.store (s.invertLeft, std::memory_order_relaxed);

        aActiveSpeaker.store (std::clamp (s.activeSpeaker, 0, 2), std::memory_order_relaxed);
        for (size_t i = 0; i < 3; ++i)
        {
            aSpeakerPair[i].store (std::max (0, s.speakers[i].outputPair), std::memory_order_relaxed);
            aSpeakerTrimDb[i].store (std::clamp (s.speakers[i].trimDb, -18.0f, 12.0f), std::memory_order_relaxed);
        }

        aRoomEqEnabled.store (s.roomEqEnabled, std::memory_order_relaxed);
        aLowFreqHz.store (std::clamp (s.lowFreqHz, 20.0f, 400.0f), std::memory_order_relaxed);
        aLowGainDb.store (std::clamp (s.lowGainDb, -12.0f, 12.0f), std::memory_order_relaxed);
        aMidFreqHz.store (std::clamp (s.midFreqHz, 150.0f, 6000.0f), std::memory_order_relaxed);
        aMidQ.store (std::clamp (s.midQ, 0.5f, 8.0f), std::memory_order_relaxed);
        aMidGainDb.store (std::clamp (s.midGainDb, -12.0f, 12.0f), std::memory_order_relaxed);
        aHighFreqHz.store (std::clamp (s.highFreqHz, 2000.0f, 16000.0f), std::memory_order_relaxed);
        aHighGainDb.store (std::clamp (s.highGainDb, -12.0f, 12.0f), std::memory_order_relaxed);

        aCueEnabled.store (s.cueEnabled, std::memory_order_relaxed);
        aCueOutputPair.store (std::max (1, s.cueOutputPair), std::memory_order_relaxed);
        aCueLevelDb.store (std::clamp (s.cueLevelDb, -60.0f, 6.0f), std::memory_order_relaxed);
        aCueDim.store (s.cueDim, std::memory_order_relaxed);
    }

    ControlRoomState ControlRoom::state() const noexcept
    {
        ControlRoomState s;
        s.enabled = aEnabled.load (std::memory_order_relaxed);
        s.monitorLevelDb = aMonitorLevelDb.load (std::memory_order_relaxed);
        s.dim = aDim.load (std::memory_order_relaxed);
        s.dimDb = aDimDb.load (std::memory_order_relaxed);
        s.mute = aMute.load (std::memory_order_relaxed);
        s.mono = aMono.load (std::memory_order_relaxed);
        s.swapLR = aSwapLR.load (std::memory_order_relaxed);
        s.invertLeft = aInvertLeft.load (std::memory_order_relaxed);

        s.activeSpeaker = aActiveSpeaker.load (std::memory_order_relaxed);
        for (size_t i = 0; i < 3; ++i)
        {
            s.speakers[i].outputPair = aSpeakerPair[i].load (std::memory_order_relaxed);
            s.speakers[i].trimDb = aSpeakerTrimDb[i].load (std::memory_order_relaxed);
        }

        s.roomEqEnabled = aRoomEqEnabled.load (std::memory_order_relaxed);
        s.lowFreqHz = aLowFreqHz.load (std::memory_order_relaxed);
        s.lowGainDb = aLowGainDb.load (std::memory_order_relaxed);
        s.midFreqHz = aMidFreqHz.load (std::memory_order_relaxed);
        s.midQ = aMidQ.load (std::memory_order_relaxed);
        s.midGainDb = aMidGainDb.load (std::memory_order_relaxed);
        s.highFreqHz = aHighFreqHz.load (std::memory_order_relaxed);
        s.highGainDb = aHighGainDb.load (std::memory_order_relaxed);

        s.cueEnabled = aCueEnabled.load (std::memory_order_relaxed);
        s.cueOutputPair = aCueOutputPair.load (std::memory_order_relaxed);
        s.cueLevelDb = aCueLevelDb.load (std::memory_order_relaxed);
        s.cueDim = aCueDim.load (std::memory_order_relaxed);
        return s;
    }

    void ControlRoom::updateEqCoefficients (float lowHz, float lowDb, float midHz, float midQ, float midDb,
                                            float highHz, float highDb) noexcept
    {
        if (lowHz == cachedLowHz && lowDb == cachedLowDb
            && midHz == cachedMidHz && midQ == cachedMidQ && midDb == cachedMidDb
            && highHz == cachedHighHz && highDb == cachedHighDb)
            return;

        makeLowShelf (sampleRate, lowHz, lowDb, lowShelf.b0, lowShelf.b1, lowShelf.b2, lowShelf.a1, lowShelf.a2);
        makePeaking (sampleRate, midHz, midQ, midDb, midBell.b0, midBell.b1, midBell.b2, midBell.a1, midBell.a2);
        makeHighShelf (sampleRate, highHz, highDb, highShelf.b0, highShelf.b1, highShelf.b2, highShelf.a1, highShelf.a2);

        cachedLowHz = lowHz; cachedLowDb = lowDb;
        cachedMidHz = midHz; cachedMidQ = midQ; cachedMidDb = midDb;
        cachedHighHz = highHz; cachedHighDb = highDb;
    }

    void ControlRoom::process (float* const* outputs, int numOutputs, int numSamples) noexcept
    {
        static const TranslateBlockContext emptyCtx {};
        process (outputs, numOutputs, numSamples, nullptr, emptyCtx);
    }

    void ControlRoom::process (float* const* outputs, int numOutputs, int numSamples,
                               TranslateMonitor* translate, const TranslateBlockContext& ctx) noexcept
    {
        if (outputs == nullptr || numOutputs <= 0 || numSamples <= 0 || outputs[0] == nullptr)
            return;

        const bool crEnabled = aEnabled.load (std::memory_order_relaxed);
        const bool cueEnabled = aCueEnabled.load (std::memory_order_relaxed);
        const bool translateWants = (translate != nullptr) && translate->wantsProcessing();
        if (! crEnabled && ! cueEnabled && ! translateWants)
            return;   // bit-transparent unity passthrough when off

        float* masterL = outputs[0];
        float* masterR = (numOutputs > 1 && outputs[1] != nullptr) ? outputs[1] : nullptr;

        // 1. Performer Cue Mix tap: strictly PRE-Translate, PRE-Room-EQ, PRE-Dim/Mute/Mono.
        const int cuePair = aCueOutputPair.load (std::memory_order_relaxed);
        if (cueEnabled)
        {
            const int cL = cuePair * 2;
            const int cR = cL + 1;
            if (cL >= 2 && cR < numOutputs && outputs[cL] != nullptr && outputs[cR] != nullptr)
            {
                const float targetCue = dbToLin (aCueLevelDb.load (std::memory_order_relaxed))
                                        * (aCueDim.load (std::memory_order_relaxed) ? dbToLin (-18.0f) : 1.0f);
                float* dstCL = outputs[cL];
                float* dstCR = outputs[cR];
                for (int i = 0; i < numSamples; ++i)
                {
                    curCueGain += smoothAlpha * (targetCue - curCueGain);
                    const float ml = masterL[i];
                    const float mr = masterR != nullptr ? masterR[i] : ml;
                    dstCL[i] += ml * curCueGain;
                    dstCR[i] += mr * curCueGain;
                }
            }
        }

        if (! crEnabled && ! translateWants)
            return;

        // Resolve active speaker pair before validating Mr Translate isolation.
        int effPair = 0;
        float spkTrimDb = 0.0f;
        if (crEnabled)
        {
            const int spk = std::clamp (aActiveSpeaker.load (std::memory_order_relaxed), 0, 2);
            const int requestedPair = aSpeakerPair[static_cast<size_t> (spk)].load (std::memory_order_relaxed);
            spkTrimDb = aSpeakerTrimDb[static_cast<size_t> (spk)].load (std::memory_order_relaxed);

            // Graceful fallback to Out 1-2 if the chosen speaker pair exceeds hardware outputs.
            const bool canRouteToPair = (requestedPair > 0)
                                        && (requestedPair * 2 + 1 < numOutputs)
                                        && (outputs[requestedPair * 2] != nullptr)
                                        && (outputs[requestedPair * 2 + 1] != nullptr);
            effPair = canRouteToPair ? requestedPair : 0;
        }

        // Validate Mr Translate safety & output-pair isolation before touching monitor audio.
        bool runTranslate = false;
        if (translateWants)
        {
            const bool cueConflict = cueEnabled && (cuePair == effPair) && (cuePair * 2 + 1 < numOutputs);
            const bool directOutConflict = (effPair >= 0 && effPair < 32)
                                        && ((ctx.directOutPairMask & (1u << static_cast<unsigned> (effPair))) != 0u);
            const bool pairUnavailable = (effPair == 0)
                                      ? (outputs[0] == nullptr)
                                      : (effPair * 2 + 1 >= numOutputs
                                         || outputs[effPair * 2] == nullptr
                                         || outputs[effPair * 2 + 1] == nullptr);

            if (ctx.inhibitForSafety)
            {
                translate->notifySafetyDisengage (ctx.inhibitReason != TranslateSafetyReason::none
                                                      ? ctx.inhibitReason
                                                      : TranslateSafetyReason::recording);
            }
            else if (cueConflict)
            {
                translate->notifySafetyDisengage (TranslateSafetyReason::outputPairConflictCue);
            }
            else if (directOutConflict)
            {
                translate->notifySafetyDisengage (TranslateSafetyReason::outputPairConflictDirectOut);
            }
            else if (pairUnavailable)
            {
                translate->notifySafetyDisengage (TranslateSafetyReason::outputPairUnavailable);
            }
            else
            {
                runTranslate = true;
            }
        }

        if (! crEnabled && ! runTranslate)
            return;

        // 2. Control Room Monitor Bus setup (only active when crEnabled == true).
        float targetGain = 1.0f;
        float targetMono = 0.0f;
        bool swapLR = false;
        bool invL = false;
        float targetEq = 0.0f;
        float* dstL = masterL;
        float* dstR = masterR;

        if (crEnabled)
        {
            if (effPair != prevEffectivePair)
            {
                // Brief fade from 0 on speaker-pair switch prevents any relay-style step pop.
                curMonitorGain = 0.0f;
                prevEffectivePair = effPair;
            }

            const bool mute = aMute.load (std::memory_order_relaxed);
            const bool dim = aDim.load (std::memory_order_relaxed);
            targetGain = mute
                             ? 0.0f
                             : dbToLin (aMonitorLevelDb.load (std::memory_order_relaxed) + spkTrimDb)
                                   * (dim ? dbToLin (aDimDb.load (std::memory_order_relaxed)) : 1.0f);
            targetMono = aMono.load (std::memory_order_relaxed) ? 1.0f : 0.0f;
            swapLR = aSwapLR.load (std::memory_order_relaxed);
            invL = aInvertLeft.load (std::memory_order_relaxed);
            targetEq = aRoomEqEnabled.load (std::memory_order_relaxed) ? 1.0f : 0.0f;

            if (targetEq > 0.0f || curEqMix > 1.0e-5f)
            {
                updateEqCoefficients (aLowFreqHz.load (std::memory_order_relaxed),
                                      aLowGainDb.load (std::memory_order_relaxed),
                                      aMidFreqHz.load (std::memory_order_relaxed),
                                      aMidQ.load (std::memory_order_relaxed),
                                      aMidGainDb.load (std::memory_order_relaxed),
                                      aHighFreqHz.load (std::memory_order_relaxed),
                                      aHighGainDb.load (std::memory_order_relaxed));
            }

            dstL = (effPair == 0) ? masterL : outputs[effPair * 2];
            dstR = (effPair == 0) ? masterR : outputs[effPair * 2 + 1];
        }

        const int maxChunk = (runTranslate && translate->scratchCapacity() > 0)
                                 ? translate->scratchCapacity()
                                 : numSamples;
        const bool hostMonoOn = crEnabled && (targetMono > 0.5f);

        for (int offset = 0; offset < numSamples; offset += maxChunk)
        {
            const int chunk = std::min (maxChunk, numSamples - offset);
            bool translateModified = false;
            float* srcL = masterL + offset;
            float* srcR = (masterR != nullptr) ? (masterR + offset) : nullptr;

            if (runTranslate)
            {
                float* sL = translate->scratchLeft();
                float* sR = translate->scratchRight();
                for (int i = 0; i < chunk; ++i)
                {
                    sL[i] = srcL[i];
                    sR[i] = (srcR != nullptr) ? srcR[i] : srcL[i];
                }

                TranslateBlockSpan shiftedSpans[translateMaxBlockSpans];
                TranslateBlockContext chunkCtx = ctx;
                if (offset > 0 && ctx.spans != nullptr && ctx.numSpans > 0)
                {
                    int outCount = 0;
                    for (int s = 0; s < ctx.numSpans && outCount < translateMaxBlockSpans; ++s)
                    {
                        const auto& sp = ctx.spans[s];
                        const int spStart = sp.sampleOffset;
                        const int spEnd = sp.sampleOffset + sp.numSamples;
                        const int ovStart = std::max (spStart, offset);
                        const int ovEnd = std::min (spEnd, offset + chunk);
                        if (ovEnd > ovStart)
                        {
                            auto& dst = shiftedSpans[outCount++];
                            dst.sampleOffset = ovStart - offset;
                            dst.numSamples = ovEnd - ovStart;
                            dst.startSeconds = sp.startSeconds + static_cast<double> (ovStart - spStart) / sampleRate;
                            dst.playing = sp.playing;
                        }
                    }
                    chunkCtx.spans = shiftedSpans;
                    chunkCtx.numSpans = outCount;
                }

                translateModified = translate->processMonitorBlock (sL, sR, chunk, chunkCtx, hostMonoOn);

                if (! crEnabled)
                {
                    if (translateModified)
                    {
                        for (int i = 0; i < chunk; ++i)
                        {
                            masterL[offset + i] = sL[i];
                            if (masterR != nullptr)
                                masterR[offset + i] = sR[i];
                        }
                    }
                    continue;
                }

                if (translateModified)
                {
                    srcL = sL;
                    srcR = sR;
                }
            }

            if (! crEnabled)
                continue;

            for (int i = 0; i < chunk; ++i)
            {
                curMonitorGain += smoothAlpha * (targetGain - curMonitorGain);
                curMonoMix += smoothAlpha * (targetMono - curMonoMix);
                curEqMix += smoothAlpha * (targetEq - curEqMix);

                float l = srcL[i];
                float r = srcR != nullptr ? srcR[i] : l;

                // Room-EQ with click-free bypass crossfade
                if (curEqMix > 1.0e-5f)
                {
                    float eqL = l;
                    float eqR = r;
                    lowShelf.processSample (eqL, eqR);
                    midBell.processSample (eqL, eqR);
                    highShelf.processSample (eqL, eqR);
                    l += (eqL - l) * curEqMix;
                    r += (eqR - r) * curEqMix;
                }

                if (swapLR)
                    std::swap (l, r);
                if (invL)
                    l = -l;

                if (curMonoMix > 1.0e-5f)
                {
                    const float m = 0.5f * (l + r);
                    l += (m - l) * curMonoMix;
                    r += (m - r) * curMonoMix;
                }

                l *= curMonitorGain;
                r *= curMonitorGain;

                const int outIdx = offset + i;
                if (effPair == 0)
                {
                    dstL[outIdx] = l;
                    if (dstR != nullptr)
                        dstR[outIdx] = r;
                }
                else
                {
                    dstL[outIdx] = l;
                    dstR[outIdx] = r;
                    // Silence Out 1-2 so Speaker A and Speaker B/C never sound simultaneously.
                    masterL[outIdx] = 0.0f;
                    if (masterR != nullptr)
                        masterR[outIdx] = 0.0f;
                }
            }
        }
    }
}
