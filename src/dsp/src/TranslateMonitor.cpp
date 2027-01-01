#include <ms/dsp/TranslateMonitor.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ms::dsp
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kButterworthQ = 0.70710678118654752440;

        inline float dbToLin (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        inline float flushDenormal (float v) noexcept
        {
            return (std::abs (v) < 1.0e-25f || ! std::isfinite (v)) ? 0.0f : v;
        }

        inline double flushDenormalD (double v) noexcept
        {
            return (std::abs (v) < 1.0e-30 || ! std::isfinite (v)) ? 0.0 : v;
        }

        TranslateBiquadCoeffs makeWeightHpf (double freqHz, double sr) noexcept
        {
            const double f = std::clamp (freqHz, 10.0, sr * 0.45);
            const double w0 = 2.0 * kPi * f / sr;
            const double cosW = std::cos (w0);
            const double sinW = std::sin (w0);
            const double alpha = sinW / (2.0 * kButterworthQ);
            const double a0 = 1.0 + alpha;
            return {
                (1.0 + cosW) * 0.5 / a0,
                -(1.0 + cosW) / a0,
                (1.0 + cosW) * 0.5 / a0,
                (-2.0 * cosW) / a0,
                (1.0 - alpha) / a0
            };
        }

        TranslateBiquadCoeffs makeWeightShelf (double freqHz, double gainDb, double sr) noexcept
        {
            const double f = std::clamp (freqHz, 10.0, sr * 0.45);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = 2.0 * kPi * f / sr;
            const double cosW = std::cos (w0);
            const double sinW = std::sin (w0);
            const double alpha = sinW * kButterworthQ;
            const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;
            const double b0 = A * ((A + 1.0) + (A - 1.0) * cosW + twoSqrtAAlpha);
            const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW);
            const double b2 = A * ((A + 1.0) + (A - 1.0) * cosW - twoSqrtAAlpha);
            const double a0 = (A + 1.0) - (A - 1.0) * cosW + twoSqrtAAlpha;
            const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW);
            const double a2 = (A + 1.0) - (A - 1.0) * cosW - twoSqrtAAlpha;
            return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
        }
    }

    void TranslateMonitor::BiquadState::processSample (const TranslateBiquadCoeffs& c, float& l, float& r) noexcept
    {
        const double inL = static_cast<double> (l);
        const double outL = c.b0 * inL + z1L;
        z1L = flushDenormalD (c.b1 * inL - c.a1 * outL + z2L);
        z2L = flushDenormalD (c.b2 * inL - c.a2 * outL);
        l = static_cast<float> (outL);

        const double inR = static_cast<double> (r);
        const double outR = c.b0 * inR + z1R;
        z1R = flushDenormalD (c.b1 * inR - c.a1 * outR + z2R);
        z2R = flushDenormalD (c.b2 * inR - c.a2 * outR);
        r = static_cast<float> (outR);
    }

    TranslateMonitor::TranslateMonitor()
    {
        rings = std::make_unique<AnalysisRings>();
        scratchL.resize (2048, 0.0f);
        scratchR.resize (2048, 0.0f);
        updateWeightingCoeffs();
    }

    void TranslateMonitor::prepare (double newSampleRate, int maximumBlockSize)
    {
        sampleRate = (std::isfinite (newSampleRate) && newSampleRate >= 8000.0) ? newSampleRate : 48000.0;
        const int cap = std::max (2048, maximumBlockSize);
        scratchL.assign (static_cast<std::size_t> (cap), 0.0f);
        scratchR.assign (static_cast<std::size_t> (cap), 0.0f);

        crossfadeStep = static_cast<float> (1.0 / std::max (1.0, sampleRate * 0.010)); // 10 ms linear crossfade
        paramSmoothAlpha = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, sampleRate * 0.005)));
        meterAlpha = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, sampleRate * 0.120)));
        corrAlpha = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, sampleRate * 0.055)));
        matchSmoothAlpha = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, sampleRate * 0.035)));
        updateWeightingCoeffs();
        chainInitialized = false;
        resetAudioState();
    }

    void TranslateMonitor::updateWeightingCoeffs() noexcept
    {
        weightHpf = makeWeightHpf (70.0, sampleRate);
        weightShelf = makeWeightShelf (1650.0, 4.0, sampleRate);
    }

    void TranslateMonitor::resetAudioState() noexcept
    {
        for (auto& s : filterStates)
            s.reset();
        dryWeightHpf.reset();
        dryWeightShelf.reset();
        profWeightHpf.reset();
        profWeightShelf.reset();
        wetMix = 0.0f;
        refMix = 0.0f;
        curSideScale = 1.0f;
        curLevelGain = 1.0f;
        curMatchDb = 0.0f;
        dryWeightPow = 0.0;
        profWeightPow = 0.0;
        corrLL = corrRR = corrLR = 0.0;
        tMatchTrimDb.store (0.0f, std::memory_order_relaxed);
        tCorrelation.store (0.0f, std::memory_order_relaxed);
        tCorrelationValid.store (false, std::memory_order_relaxed);
        tMonitorPeakLin.store (0.0f, std::memory_order_relaxed);
        tActiveEngaged.store (false, std::memory_order_relaxed);
        tReferenceAudible.store (false, std::memory_order_relaxed);
        tReferencePastEof.store (false, std::memory_order_relaxed);
        ringWritePos.store (0, std::memory_order_release);
        ringRefValid.store (false, std::memory_order_relaxed);
    }

    void TranslateMonitor::reset() noexcept
    {
        aResetSeq.fetch_add (1, std::memory_order_release);
        tMatchTrimDb.store (0.0f, std::memory_order_relaxed);
        tCorrelation.store (0.0f, std::memory_order_relaxed);
        tCorrelationValid.store (false, std::memory_order_relaxed);
        tMonitorPeakLin.store (0.0f, std::memory_order_relaxed);
        tActiveEngaged.store (false, std::memory_order_relaxed);
        tReferenceAudible.store (false, std::memory_order_relaxed);
        tReferencePastEof.store (false, std::memory_order_relaxed);
        tSafetyReason.store (static_cast<std::uint8_t> (TranslateSafetyReason::none), std::memory_order_relaxed);
    }

    void TranslateMonitor::setControlState (const TranslateControlState& st) noexcept
    {
        const auto p = sanitizeTranslateProfile (st.profile);
        aLowCutHz.store (p.lowCutHz, std::memory_order_relaxed);
        aHighCutHz.store (p.highCutHz, std::memory_order_relaxed);
        aWidthPct.store (p.widthPct, std::memory_order_relaxed);
        aMono.store (p.mono, std::memory_order_relaxed);
        aBassDb.store (p.bassDb, std::memory_order_relaxed);
        aPresenceDb.store (p.presenceDb, std::memory_order_relaxed);
        aAirDb.store (p.airDb, std::memory_order_relaxed);
        aLevelDb.store (p.levelDb, std::memory_order_relaxed);
        aMatchLevels.store (p.matchLevels, std::memory_order_relaxed);
        aSource.store (static_cast<std::uint8_t> (st.source), std::memory_order_relaxed);
        aOpen.store (st.open, std::memory_order_relaxed);
        aActive.store (st.active, std::memory_order_release);
    }

    TranslateControlState TranslateMonitor::controlState() const noexcept
    {
        TranslateControlState st;
        st.open = aOpen.load (std::memory_order_relaxed);
        st.active = aActive.load (std::memory_order_acquire);
        st.source = static_cast<TranslateSource> (aSource.load (std::memory_order_relaxed));
        st.profile.lowCutHz = aLowCutHz.load (std::memory_order_relaxed);
        st.profile.highCutHz = aHighCutHz.load (std::memory_order_relaxed);
        st.profile.widthPct = aWidthPct.load (std::memory_order_relaxed);
        st.profile.mono = aMono.load (std::memory_order_relaxed);
        st.profile.bassDb = aBassDb.load (std::memory_order_relaxed);
        st.profile.presenceDb = aPresenceDb.load (std::memory_order_relaxed);
        st.profile.airDb = aAirDb.load (std::memory_order_relaxed);
        st.profile.levelDb = aLevelDb.load (std::memory_order_relaxed);
        st.profile.matchLevels = aMatchLevels.load (std::memory_order_relaxed);
        return st;
    }

    const TranslateReferenceBuffer* TranslateMonitor::swapReferenceBuffer (const TranslateReferenceBuffer* next) noexcept
    {
        return aReference.exchange (next, std::memory_order_acq_rel);
    }

    void TranslateMonitor::disengage() noexcept
    {
        aActive.store (false, std::memory_order_release);
        aSource.store (static_cast<std::uint8_t> (TranslateSource::mix), std::memory_order_relaxed);
        aOpen.store (false, std::memory_order_relaxed);
        // A reason from an earlier session must not switch off the next one before its first block.
        tSafetyReason.store (static_cast<std::uint8_t> (TranslateSafetyReason::none), std::memory_order_relaxed);
        tActiveEngaged.store (false, std::memory_order_relaxed);
        tReferenceAudible.store (false, std::memory_order_relaxed);
    }

    bool TranslateMonitor::wantsProcessing() const noexcept
    {
        return aOpen.load (std::memory_order_relaxed)
            || aActive.load (std::memory_order_acquire)
            || aSource.load (std::memory_order_relaxed) == static_cast<std::uint8_t> (TranslateSource::reference)
            || wetMix > 1.0e-5f
            || refMix > 1.0e-5f;
    }

    void TranslateMonitor::notifySafetyDisengage (TranslateSafetyReason reason) noexcept
    {
        // Immediately release audition on the audio thread so the first affected block stays clean.
        aActive.store (false, std::memory_order_release);
        aSource.store (static_cast<std::uint8_t> (TranslateSource::mix), std::memory_order_relaxed);
        wetMix = 0.0f;
        refMix = 0.0f;
        tActiveEngaged.store (false, std::memory_order_relaxed);
        tReferenceAudible.store (false, std::memory_order_relaxed);
        tSafetyReason.store (static_cast<std::uint8_t> (reason), std::memory_order_relaxed);
        aProcessedBlocks.fetch_add (1, std::memory_order_release);
    }

    void TranslateMonitor::sampleReferenceAt (const TranslateReferenceBuffer& ref, double srcPos,
                                              float& outL, float& outR) const noexcept
    {
        const int n = ref.numSamples();
        if (n <= 0 || srcPos < 0.0 || srcPos >= static_cast<double> (n))
        {
            outL = outR = 0.0f;
            return;
        }
        const int i1 = static_cast<int> (srcPos);
        const float t = static_cast<float> (srcPos - static_cast<double> (i1));
        const int i0 = std::max (0, i1 - 1);
        const int i2 = std::min (n - 1, i1 + 1);
        const int i3 = std::min (n - 1, i1 + 2);

        auto hermite = [t] (float y0, float y1, float y2, float y3) noexcept -> float
        {
            const float c0 = y1;
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            return ((c3 * t + c2) * t + c1) * t + c0;
        };

        const float g = ref.matchGainLinear;
        outL = hermite (ref.left[static_cast<std::size_t> (i0)],
                        ref.left[static_cast<std::size_t> (i1)],
                        ref.left[static_cast<std::size_t> (i2)],
                        ref.left[static_cast<std::size_t> (i3)]) * g;
        outR = hermite (ref.right[static_cast<std::size_t> (i0)],
                        ref.right[static_cast<std::size_t> (i1)],
                        ref.right[static_cast<std::size_t> (i2)],
                        ref.right[static_cast<std::size_t> (i3)]) * g;
    }

    void TranslateMonitor::writeAnalysisSample (float monL, float monR, float mL, float mR,
                                                float rL, float rR, bool refValid) noexcept
    {
        if (rings == nullptr)
            return;
        const auto pos = ringWritePos.load (std::memory_order_relaxed);
        const auto idx = static_cast<std::size_t> (pos & (analysisRingCapacity - 1));
        rings->monL[idx] = monL;
        rings->monR[idx] = monR;
        rings->mixL[idx] = mL;
        rings->mixR[idx] = mR;
        rings->refL[idx] = rL;
        rings->refR[idx] = rR;
        ringRefValid.store (refValid, std::memory_order_relaxed);
        ringWritePos.store (pos + 1, std::memory_order_release);
    }

    bool TranslateMonitor::processMonitorBlock (float* bufL, float* bufR, int numSamples,
                                                const TranslateBlockContext& ctx, bool hostMonoActive) noexcept
    {
        if (bufL == nullptr || numSamples <= 0)
        {
            aProcessedBlocks.fetch_add (1, std::memory_order_release);
            return false;
        }

        const auto seq = aResetSeq.load (std::memory_order_acquire);
        if (seq != lastResetSeq)
        {
            resetAudioState();
            lastResetSeq = seq;
        }

        tSafetyReason.store (static_cast<std::uint8_t> (TranslateSafetyReason::none), std::memory_order_relaxed);
        tHostMonoActive.store (hostMonoActive, std::memory_order_relaxed);

        const bool isOpen = aOpen.load (std::memory_order_relaxed);
        const bool reqActive = aActive.load (std::memory_order_acquire);
        const auto reqSource = static_cast<TranslateSource> (aSource.load (std::memory_order_relaxed));
        const auto* refBuf = aReference.load (std::memory_order_acquire);
        const bool hasRef = (refBuf != nullptr && refBuf->numSamples() > 0 && refBuf->sampleRate > 0.0);

        if (reqSource != prevSource || (hasRef && refBuf->generation != prevRefGen))
        {
            // Reset match gain & weighting accumulators cleanly on source or reference change.
            curMatchDb = 0.0f;
            dryWeightPow = 0.0;
            profWeightPow = 0.0;
            dryWeightHpf.reset();
            dryWeightShelf.reset();
            profWeightHpf.reset();
            profWeightShelf.reset();
            prevSource = reqSource;
            prevRefGen = hasRef ? refBuf->generation : 0;
        }

        TranslateProfile prof;
        prof.lowCutHz = aLowCutHz.load (std::memory_order_relaxed);
        prof.highCutHz = aHighCutHz.load (std::memory_order_relaxed);
        prof.widthPct = aWidthPct.load (std::memory_order_relaxed);
        prof.mono = aMono.load (std::memory_order_relaxed);
        prof.bassDb = aBassDb.load (std::memory_order_relaxed);
        prof.presenceDb = aPresenceDb.load (std::memory_order_relaxed);
        prof.airDb = aAirDb.load (std::memory_order_relaxed);
        prof.levelDb = aLevelDb.load (std::memory_order_relaxed);
        prof.matchLevels = aMatchLevels.load (std::memory_order_relaxed);

        if (! chainInitialized || ! translateToneMatches (prof, cachedProfile))
        {
            chain = computeTranslateFilterChain (prof, sampleRate);
            cachedProfile = prof;
            chainInitialized = true;
        }

        // Side-scale: local Mono overrides Width; if host Mono is already ON, avoid redundant folding
        // while keeping width adjustments transparent when local Mono is OFF.
        const float targetSideScale = prof.mono ? (hostMonoActive ? 1.0f : 0.0f) : (prof.widthPct * 0.01f);
        const float targetLevelGain = dbToLin (prof.levelDb);
        const float targetWet = reqActive ? 1.0f : 0.0f;

        // If neither active nor Reference nor settling crossfade, only capture analysis tap when open
        // and leave output buffers bit-exact untouched!
        const bool wantReference = (reqSource == TranslateSource::reference) && hasRef;
        if (! reqActive && ! wantReference && wetMix <= 1.0e-6f && refMix <= 1.0e-6f)
        {
            wetMix = 0.0f;
            refMix = 0.0f;
            float blockPeak = 0.0f;
            if (isOpen)
            {
                int spanIdx = 0;
                for (int i = 0; i < numSamples; ++i)
                {
                    const float ml = bufL[i];
                    const float mr = (bufR != nullptr) ? bufR[i] : ml;
                    blockPeak = std::max (blockPeak, std::max (std::abs (ml), std::abs (mr)));

                    corrLL += corrAlpha * (static_cast<double> (ml) * ml - corrLL);
                    corrRR += corrAlpha * (static_cast<double> (mr) * mr - corrRR);
                    corrLR += corrAlpha * (static_cast<double> (ml) * mr - corrLR);

                    float rL = 0.0f, rR = 0.0f;
                    bool rValid = false;
                    if (hasRef && ctx.spans != nullptr && ctx.numSpans > 0)
                    {
                        while (spanIdx + 1 < ctx.numSpans
                               && i >= ctx.spans[spanIdx].sampleOffset + ctx.spans[spanIdx].numSamples)
                            ++spanIdx;
                        const auto& sp = ctx.spans[spanIdx];
                        if (sp.playing && i >= sp.sampleOffset && i < sp.sampleOffset + sp.numSamples)
                        {
                            const double sec = sp.startSeconds + static_cast<double> (i - sp.sampleOffset) / sampleRate;
                            const double srcPos = sec * refBuf->sampleRate;
                            if (srcPos >= 0.0 && srcPos < static_cast<double> (refBuf->numSamples()))
                            {
                                sampleReferenceAt (*refBuf, srcPos, rL, rR);
                                rValid = true;
                            }
                        }
                    }
                    writeAnalysisSample (ml, mr, ml, mr, rL, rR, rValid);
                }
            }
            const double denom = std::sqrt (std::max (0.0, corrLL) * std::max (0.0, corrRR));
            const bool corrOk = (std::sqrt (std::max (0.0, corrLL)) > 3.162e-4)
                             && (std::sqrt (std::max (0.0, corrRR)) > 3.162e-4)
                             && denom > 1.0e-12;
            tCorrelationValid.store (corrOk, std::memory_order_relaxed);
            tCorrelation.store (corrOk ? static_cast<float> (std::clamp (corrLR / denom, -1.0, 1.0)) : 0.0f,
                                std::memory_order_relaxed);
            tMatchTrimDb.store (0.0f, std::memory_order_relaxed);
            tMonitorPeakLin.store (blockPeak, std::memory_order_relaxed);
            tActiveEngaged.store (false, std::memory_order_relaxed);
            tReferenceAudible.store (false, std::memory_order_relaxed);
            tReferencePastEof.store (false, std::memory_order_relaxed);
            aProcessedBlocks.fetch_add (1, std::memory_order_release);
            return false;
        }

        // Active audition, Reference source, or smooth crossfade settle.
        float blockPeak = 0.0f;
        bool pastEofThisBlock = false;
        int spanIdx = 0;

        for (int i = 0; i < numSamples; ++i)
        {
            const float mixL = bufL[i];
            const float mixR = (bufR != nullptr) ? bufR[i] : mixL;

            // Sample aligned Reference from exact DAW BlockSpan timeline (zero independent transport/looping).
            float refL = 0.0f, refR = 0.0f;
            bool refSampleAvailable = false;
            bool spanPlaying = false;
            if (hasRef && ctx.spans != nullptr && ctx.numSpans > 0)
            {
                while (spanIdx + 1 < ctx.numSpans
                       && i >= ctx.spans[spanIdx].sampleOffset + ctx.spans[spanIdx].numSamples)
                    ++spanIdx;
                const auto& sp = ctx.spans[spanIdx];
                if (i >= sp.sampleOffset && i < sp.sampleOffset + sp.numSamples)
                {
                    spanPlaying = sp.playing;
                    if (sp.playing)
                    {
                        const double sec = sp.startSeconds + static_cast<double> (i - sp.sampleOffset) / sampleRate;
                        const double srcPos = sec * refBuf->sampleRate;
                        if (srcPos >= 0.0 && srcPos < static_cast<double> (refBuf->numSamples()))
                        {
                            sampleReferenceAt (*refBuf, srcPos, refL, refR);
                            refSampleAvailable = true;
                        }
                        else if (srcPos >= static_cast<double> (refBuf->numSamples()))
                        {
                            pastEofThisBlock = true;
                        }
                    }
                }
            }

            // Target source crossfade: if Reference is selected and playing past EOF, fade smoothly back to Mix!
            // If transport is stopped while Reference is selected, output Reference silence cleanly (never loop).
            const bool useRefTarget = wantReference && (! spanPlaying || refSampleAvailable);
            const float targetRefMix = useRefTarget ? 1.0f : 0.0f;
            if (refMix < targetRefMix)
                refMix = std::min (targetRefMix, refMix + crossfadeStep);
            else if (refMix > targetRefMix)
                refMix = std::max (targetRefMix, refMix - crossfadeStep);

            // Complementary source selection (no midpoint boost)
            const float srcL = mixL * (1.0f - refMix) + refL * refMix;
            const float srcR = mixR * (1.0f - refMix) + refR * refMix;

            // Pre-fold source stereo correlation (measured BEFORE width/mono folding!)
            corrLL += corrAlpha * (static_cast<double> (srcL) * srcL - corrLL);
            corrRR += corrAlpha * (static_cast<double> (srcR) * srcR - corrRR);
            corrLR += corrAlpha * (static_cast<double> (srcL) * srcR - corrLR);

            // Smooth width & level parameters
            curSideScale += paramSmoothAlpha * (targetSideScale - curSideScale);
            curLevelGain += paramSmoothAlpha * (targetLevelGain - curLevelGain);

            // Width / Mono fold
            const float mid = 0.5f * (srcL + srcR);
            const float side = 0.5f * (srcL - srcR) * curSideScale;
            float pL = mid + side;
            float pR = mid - side;

            // 5-stage cascaded translation filters (skipping bypassed/flat stages)
            for (std::size_t st = 0; st < chain.stages.size(); ++st)
            {
                if (chain.active[st])
                    filterStates[st].processSample (chain.stages[st], pL, pR);
            }

            // Weighted level compensation (analysis-only 70 Hz HPF + +4 dB @ 1650 Hz shelf)
            float wdL = srcL, wdR = srcR;
            dryWeightHpf.processSample (weightHpf, wdL, wdR);
            dryWeightShelf.processSample (weightShelf, wdL, wdR);
            const double dPow = 0.5 * (static_cast<double> (wdL) * wdL + static_cast<double> (wdR) * wdR);
            dryWeightPow += meterAlpha * (dPow - dryWeightPow);

            float wpL = pL, wpR = pR;
            profWeightHpf.processSample (weightHpf, wpL, wpR);
            profWeightShelf.processSample (weightShelf, wpL, wpR);
            const double pPow = 0.5 * (static_cast<double> (wpL) * wpL + static_cast<double> (wpR) * wpR);
            profWeightPow += meterAlpha * (pPow - profWeightPow);

            // Silence gate: < -70 dBFS weighted RMS (power < 1e-7) holds last valid trim
            if (dryWeightPow >= 1.0e-7 && profWeightPow >= 1.0e-10)
            {
                const double rawDb = std::clamp (10.0 * std::log10 (dryWeightPow / profWeightPow), -12.0, 12.0);
                curMatchDb += matchSmoothAlpha * (static_cast<float> (rawDb) - curMatchDb);
            }

            const float appliedMatchDb = prof.matchLevels ? curMatchDb : 0.0f;
            const float matchGain = prof.matchLevels ? dbToLin (appliedMatchDb) : 1.0f;
            const float activeL = pL * matchGain * curLevelGain;
            const float activeR = pR * matchGain * curLevelGain;

            // Complementary wet/dry crossfade between clean source and active Translate profile
            if (wetMix < targetWet)
                wetMix = std::min (targetWet, wetMix + crossfadeStep);
            else if (wetMix > targetWet)
                wetMix = std::max (targetWet, wetMix - crossfadeStep);

            const float outL = flushDenormal (srcL * (1.0f - wetMix) + activeL * wetMix);
            const float outR = flushDenormal (srcR * (1.0f - wetMix) + activeR * wetMix);

            bufL[i] = outL;
            if (bufR != nullptr)
                bufR[i] = outR;

            blockPeak = std::max (blockPeak, std::max (std::abs (outL), std::abs (outR)));

            if (isOpen)
                writeAnalysisSample (outL, outR, mixL, mixR, refL, refR, refSampleAvailable);
        }

        const double denom = std::sqrt (std::max (0.0, corrLL) * std::max (0.0, corrRR));
        const bool corrOk = (std::sqrt (std::max (0.0, corrLL)) > 1.0e-4)
                         && (std::sqrt (std::max (0.0, corrRR)) > 1.0e-4)
                         && denom > 1.0e-12;
        tCorrelationValid.store (corrOk, std::memory_order_relaxed);
        tCorrelation.store (corrOk ? static_cast<float> (std::clamp (corrLR / denom, -1.0, 1.0)) : 0.0f,
                            std::memory_order_relaxed);
        tMatchTrimDb.store (prof.matchLevels && reqActive ? curMatchDb : 0.0f, std::memory_order_relaxed);
        tMonitorPeakLin.store (blockPeak, std::memory_order_relaxed);
        tActiveEngaged.store (reqActive || wetMix > 1.0e-5f, std::memory_order_relaxed);
        tReferenceAudible.store (refMix > 0.5f, std::memory_order_relaxed);
        tReferencePastEof.store (pastEofThisBlock && wantReference, std::memory_order_relaxed);
        aProcessedBlocks.fetch_add (1, std::memory_order_release);
        return true;
    }

    TranslateTelemetry TranslateMonitor::telemetry() const noexcept
    {
        TranslateTelemetry t;
        t.matchTrimDb = tMatchTrimDb.load (std::memory_order_relaxed);
        t.sourceCorrelation = tCorrelation.load (std::memory_order_relaxed);
        t.correlationValid = tCorrelationValid.load (std::memory_order_relaxed);
        const float pk = tMonitorPeakLin.load (std::memory_order_relaxed);
        t.monitorPeakDbfs = (pk > 1.0e-6f) ? (20.0f * std::log10 (pk)) : -120.0f;
        t.activeEngaged = tActiveEngaged.load (std::memory_order_relaxed);
        t.referenceAudible = tReferenceAudible.load (std::memory_order_relaxed);
        t.referencePastEof = tReferencePastEof.load (std::memory_order_relaxed);
        t.hostMonoActive = tHostMonoActive.load (std::memory_order_relaxed);
        t.safetyReason = static_cast<TranslateSafetyReason> (tSafetyReason.load (std::memory_order_relaxed));
        t.processedBlocks = aProcessedBlocks.load (std::memory_order_acquire);
        return t;
    }

    int TranslateMonitor::readAnalysisTap (AnalysisTap& dst, int count) const
    {
        if (count <= 0 || rings == nullptr)
            return 0;
        const int n = std::min (count, analysisRingCapacity);
        const auto head = ringWritePos.load (std::memory_order_acquire);
        const int available = static_cast<int> (std::min<std::uint64_t> (head, static_cast<std::uint64_t> (n)));
        if (available <= 0)
            return 0;

        dst.monitoredL.resize (static_cast<std::size_t> (available));
        dst.monitoredR.resize (static_cast<std::size_t> (available));
        dst.mixL.resize (static_cast<std::size_t> (available));
        dst.mixR.resize (static_cast<std::size_t> (available));
        dst.refL.resize (static_cast<std::size_t> (available));
        dst.refR.resize (static_cast<std::size_t> (available));

        const std::uint64_t start = head - static_cast<std::uint64_t> (available);
        for (int i = 0; i < available; ++i)
        {
            const auto idx = static_cast<std::size_t> ((start + static_cast<std::uint64_t> (i)) & (analysisRingCapacity - 1));
            dst.monitoredL[static_cast<std::size_t> (i)] = rings->monL[idx];
            dst.monitoredR[static_cast<std::size_t> (i)] = rings->monR[idx];
            dst.mixL[static_cast<std::size_t> (i)] = rings->mixL[idx];
            dst.mixR[static_cast<std::size_t> (i)] = rings->mixR[idx];
            dst.refL[static_cast<std::size_t> (i)] = rings->refL[idx];
            dst.refR[static_cast<std::size_t> (i)] = rings->refR[idx];
        }
        dst.hasReference = ringRefValid.load (std::memory_order_relaxed);
        dst.sampleRate = sampleRate;
        return available;
    }
}
