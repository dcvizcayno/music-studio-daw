#include <ms/dsp/SpectralRepair.h>
#include <ms/dsp/Spectrum.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ms::dsp::spectralRepair
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kMinHzFloor = 20.0f;

        [[nodiscard]] inline float safeSample (float x) noexcept
        {
            return (std::isfinite (x) && std::abs (x) >= 1.0e-20f) ? x : 0.0f;
        }

        [[nodiscard]] inline float dbToLin (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float linToDb (float lin) noexcept
        {
            return lin > 1.584893e-5f ? 20.0f * std::log10 (lin) : -96.0f;
        }

        /** Inverse FFT reusing ms::dsp::spectrum::fft via conjugation: IFFT(X) = conj(FFT(conj(X))) / N. */
        void ifft (std::vector<float>& interleaved, int n)
        {
            for (int i = 0; i < n; ++i)
                interleaved[static_cast<size_t> (2 * i + 1)] = -interleaved[static_cast<size_t> (2 * i + 1)];
            spectrum::fft (interleaved, n);
            const float inv = 1.0f / static_cast<float> (n);
            for (int i = 0; i < n; ++i)
            {
                interleaved[static_cast<size_t> (2 * i)] *= inv;
                interleaved[static_cast<size_t> (2 * i + 1)] = -interleaved[static_cast<size_t> (2 * i + 1)] * inv;
            }
        }

        [[nodiscard]] const std::vector<float>& sqrtHannWindow()
        {
            static const std::vector<float> win = []
            {
                std::vector<float> w (static_cast<size_t> (fftSize));
                for (int i = 0; i < fftSize; ++i)
                    w[static_cast<size_t> (i)] = std::sqrt (0.5f * (1.0f - std::cos (2.0f * kPi * static_cast<float> (i) / static_cast<float> (fftSize))));
                return w;
            }();
            return win;
        }

        /** Smooth cosine ramp: 1 inside, smooth drop to 0 over `feather` distance outside. */
        [[nodiscard]] inline float featherWeight (float distOutside, float feather) noexcept
        {
            if (distOutside <= 0.0f)
                return 1.0f;
            if (feather <= 1.0e-6f || distOutside >= feather)
                return 0.0f;
            const float u = distOutside / feather;
            return 0.5f * (1.0f + std::cos (kPi * u));
        }

        /** Point-in-polygon (ray casting) + minimum distance to polygon edges in (timeSec, log2Hz) space. */
        struct PolyPoint { float x, y; };

        [[nodiscard]] bool pointInPolygon (float px, float py, const std::vector<PolyPoint>& poly) noexcept
        {
            bool inside = false;
            const size_t n = poly.size();
            for (size_t i = 0, j = n - 1; i < n; j = i++)
            {
                const float xi = poly[i].x, yi = poly[i].y;
                const float xj = poly[j].x, yj = poly[j].y;
                const bool intersect = ((yi > py) != (yj > py))
                                       && (px < (xj - xi) * (py - yi) / ((yj - yi) + 1.0e-12f) + xi);
                if (intersect)
                    inside = ! inside;
            }
            return inside;
        }

        [[nodiscard]] float distToSegment (float px, float py, float ax, float ay, float bx, float by) noexcept
        {
            const float dx = bx - ax, dy = by - ay;
            const float lenSq = dx * dx + dy * dy;
            if (lenSq <= 1.0e-12f)
                return std::hypot (px - ax, py - ay);
            const float t = std::clamp (((px - ax) * dx + (py - ay) * dy) / lenSq, 0.0f, 1.0f);
            return std::hypot (px - (ax + t * dx), py - (ay + t * dy));
        }

        /** Computes per-(frame, bin) mask in [0, 1] shared identically by all channels. */
        struct MaskGrid
        {
            int numFrames = 0;
            std::vector<float> values; // [frame * numBins + bin]
            int nonZeroBins = 0;
            int firstActiveFrame = 0;
            int lastActiveFrame = -1;
        };

        MaskGrid buildMask (const Selection& sel, int numFrames, int padSamples, double sampleRate)
        {
            MaskGrid grid;
            grid.numFrames = numFrames;
            grid.values.assign (static_cast<size_t> (numFrames) * static_cast<size_t> (numBins), 0.0f);

            const float fTimeSec = std::clamp (sel.featherTimeMs, 0.0f, 100.0f) * 0.001f;
            const float fOct = std::clamp (sel.featherOctaves, 0.0f, 1.0f);
            const double nyquist = sampleRate * 0.5;
            const double binHzStep = sampleRate / static_cast<double> (fftSize);

            const double tMin = std::min (sel.startSec, sel.endSec);
            const double tMax = std::max (sel.startSec, sel.endSec);
            const float loLog = std::log2 (std::max (kMinHzFloor, std::min (sel.lowHz, sel.highHz)));
            const float hiLog = std::log2 (std::min (static_cast<float> (nyquist), std::max (sel.lowHz, sel.highHz)));

            std::vector<PolyPoint> poly;
            double polyTMin = tMin, polyTMax = tMax;
            float polyLoLog = loLog, polyHiLog = hiLog;
            const bool useFreehand = (sel.shape == SelectionShape::freehand && sel.polygon.size() >= 3);
            if (useFreehand)
            {
                poly.reserve (sel.polygon.size());
                polyTMin = 1.0e12; polyTMax = -1.0e12;
                polyLoLog = 100.0f; polyHiLog = -100.0f;
                for (const auto& [pt, phz] : sel.polygon)
                {
                    const float ly = std::log2 (std::clamp (phz, kMinHzFloor, static_cast<float> (nyquist)));
                    poly.push_back ({ static_cast<float> (pt), ly });
                    polyTMin = std::min (polyTMin, pt);
                    polyTMax = std::max (polyTMax, pt);
                    polyLoLog = std::min (polyLoLog, ly);
                    polyHiLog = std::max (polyHiLog, ly);
                }
            }

            grid.firstActiveFrame = numFrames;
            grid.lastActiveFrame = -1;

            // Normalized scale for freehand edge feathering
            const float timeScale = std::max (0.005f, fTimeSec);
            const float freqScale = std::max (0.04f, fOct);

            for (int f = 0; f < numFrames; ++f)
            {
                // Frame center in source audio seconds (accounting for left reflection padding)
                const double frameCenterSample = static_cast<double> (f * hopSize + fftSize / 2 - padSamples);
                const double frameSec = frameCenterSample / sampleRate;

                if (frameSec < (useFreehand ? polyTMin : tMin) - fTimeSec - 0.001
                    || frameSec > (useFreehand ? polyTMax : tMax) + fTimeSec + 0.001)
                    continue;

                bool frameHasMask = false;
                for (int k = 0; k < numBins; ++k)
                {
                    const float hz = std::max (kMinHzFloor, static_cast<float> (k * binHzStep));
                    const float logHz = std::log2 (hz);
                    float m = 0.0f;

                    if (! useFreehand)
                    {
                        float dTime = 0.0f;
                        if (frameSec < tMin) dTime = static_cast<float> (tMin - frameSec);
                        else if (frameSec > tMax) dTime = static_cast<float> (frameSec - tMax);

                        float dOct = 0.0f;
                        if (logHz < loLog) dOct = loLog - logHz;
                        else if (logHz > hiLog) dOct = logHz - hiLog;

                        m = featherWeight (dTime, fTimeSec) * featherWeight (dOct, fOct);
                    }
                    else
                    {
                        if (logHz < polyLoLog - fOct - 0.01f || logHz > polyHiLog + fOct + 0.01f)
                            continue;
                        const float px = static_cast<float> (frameSec);
                        const float py = logHz;
                        if (pointInPolygon (px, py, poly))
                        {
                            m = 1.0f;
                        }
                        else if (fTimeSec > 0.0f || fOct > 0.0f)
                        {
                            float minNormDist = 1.0e9f;
                            const size_t pn = poly.size();
                            for (size_t i = 0, j = pn - 1; i < pn; j = i++)
                            {
                                const float d = distToSegment (px / timeScale, py / freqScale,
                                                               poly[j].x / timeScale, poly[j].y / freqScale,
                                                               poly[i].x / timeScale, poly[i].y / freqScale);
                                minNormDist = std::min (minNormDist, d);
                            }
                            m = featherWeight (minNormDist, 1.0f);
                        }
                    }

                    if (m > 1.0e-5f)
                    {
                        grid.values[static_cast<size_t> (f) * static_cast<size_t> (numBins) + static_cast<size_t> (k)] = m;
                        ++grid.nonZeroBins;
                        frameHasMask = true;
                    }
                }
                if (frameHasMask)
                {
                    grid.firstActiveFrame = std::min (grid.firstActiveFrame, f);
                    grid.lastActiveFrame = std::max (grid.lastActiveFrame, f);
                }
            }
            return grid;
        }

        /** Symmetric reflection-padded read into [0..paddedLen) so boundaries at sample 0 and N-1
            never suffer window-edge amplitude droop. */
        [[nodiscard]] float readReflected (const float* src, int numSamples, int pad, int idx) noexcept
        {
            if (numSamples <= 0)
                return 0.0f;
            int s = idx - pad;
            if (numSamples == 1)
                return safeSample (src[0]);
            while (s < 0 || s >= numSamples)
            {
                if (s < 0) s = -s;
                if (s >= numSamples) s = 2 * (numSamples - 1) - s;
            }
            return safeSample (src[s]);
        }

        [[nodiscard]] float rangeRmsDb (const float* buf, int from, int to) noexcept
        {
            if (buf == nullptr || to <= from)
                return -96.0f;
            double sum = 0.0;
            for (int i = from; i < to; ++i)
                sum += static_cast<double> (buf[i]) * buf[i];
            return linToDb (static_cast<float> (std::sqrt (sum / static_cast<double> (to - from))));
        }
    }

    // =========================================================================
    float hzToNormY (float hz, float minHz, float maxHz) noexcept
    {
        const float lo = std::log2 (std::max (kMinHzFloor, minHz));
        const float hi = std::log2 (std::max (minHz + 1.0f, maxHz));
        const float v = std::log2 (std::clamp (hz, std::max (kMinHzFloor, minHz), std::max (minHz + 1.0f, maxHz)));
        return 1.0f - std::clamp ((v - lo) / std::max (1.0e-5f, hi - lo), 0.0f, 1.0f);
    }

    float normYToHz (float normY, float minHz, float maxHz) noexcept
    {
        const float lo = std::log2 (std::max (kMinHzFloor, minHz));
        const float hi = std::log2 (std::max (minHz + 1.0f, maxHz));
        const float t = 1.0f - std::clamp (normY, 0.0f, 1.0f);
        return std::pow (2.0f, lo + t * (hi - lo));
    }

    bool Selection::isValid (double durationSec, double sampleRate) const noexcept
    {
        if (durationSec <= 0.0 || sampleRate <= 8000.0)
            return false;
        const double nyquist = sampleRate * 0.5;
        if (shape == SelectionShape::freehand)
        {
            if (polygon.size() < 3)
                return false;
            double tLo = 1.0e12, tHi = -1.0e12;
            float fLo = 1.0e9f, fHi = -1.0e9f;
            for (const auto& [t, hz] : polygon)
            {
                if (! std::isfinite (t) || ! std::isfinite (hz))
                    return false;
                tLo = std::min (tLo, t);
                tHi = std::max (tHi, t);
                fLo = std::min (fLo, hz);
                fHi = std::max (fHi, hz);
            }
            return (tHi - tLo) > 1.0e-4 && (fHi - fLo) > 1.0f
                   && tHi > 0.0 && tLo < durationSec && fHi > 0.0f && fLo < static_cast<float> (nyquist);
        }

        if (! std::isfinite (startSec) || ! std::isfinite (endSec)
            || ! std::isfinite (lowHz) || ! std::isfinite (highHz))
            return false;
        const double tLo = std::min (startSec, endSec);
        const double tHi = std::max (startSec, endSec);
        const float fLo = std::min (lowHz, highHz);
        const float fHi = std::max (lowHz, highHz);
        return (tHi - tLo) > 1.0e-4 && (fHi - fLo) > 1.0f
               && tHi > 0.0 && tLo < durationSec && fHi > 0.0f && fLo < static_cast<float> (nyquist);
    }

    // =========================================================================
    Report process (const float* const* inChannels, float* const* outChannels,
                    int numChannels, int numSamples, double sampleRate,
                    const Request& request,
                    const std::atomic<bool>* cancelFlag)
    {
        Report rep;
        if (inChannels == nullptr || outChannels == nullptr || numChannels <= 0 || numSamples <= 0 || sampleRate <= 8000.0)
        {
            rep.error = "Invalid audio buffer or sample rate.";
            return rep;
        }
        if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
        {
            rep.cancelled = true;
            rep.error = "Spectral repair cancelled.";
            return rep;
        }

        // Reject stale selections explicitly
        if (! request.expectedSourceFile.empty() && ! request.selection.sourceFile.empty()
            && request.expectedSourceFile != request.selection.sourceFile)
        {
            rep.error = "Spectral selection is stale (source audio file changed). Make a fresh selection.";
            return rep;
        }
        if (request.expectedRevision != 0 && request.selection.sourceRevision != 0
            && request.expectedRevision != request.selection.sourceRevision)
        {
            rep.error = "Spectral selection is stale (clip was edited). Make a fresh selection.";
            return rep;
        }

        const double durationSec = static_cast<double> (numSamples) / sampleRate;
        if (! request.selection.isValid (durationSec, sampleRate))
        {
            rep.error = "Spectral selection is empty or out of range.";
            return rep;
        }

        const int pad = fftSize;
        const int paddedLen = numSamples + 2 * pad;
        const int numFrames = std::max (1, (paddedLen - fftSize) / hopSize + 1);
        const auto mask = buildMask (request.selection, numFrames, pad, sampleRate);
        if (mask.nonZeroBins == 0)
        {
            rep.error = "Spectral selection covers zero frequency bins.";
            return rep;
        }

        const auto& win = sqrtHannWindow();
        const float attenLin = dbToLin (-std::clamp (request.attenuationDb, 0.0f, 60.0f));
        const Operation effectiveOp = (request.operation == Operation::removedSound)
                                          ? (request.monitorTarget == Operation::repairInterpolate ? Operation::repairInterpolate : Operation::attenuate)
                                          : request.operation;
        const bool wantRemoved = (request.operation == Operation::removedSound);

        // COLA scale for 4x-overlap sqrt-Hann window: sum of w^2 every hop = 2.0 -> 0.5f
        constexpr float colaScale = 0.5f;

        std::vector<float> fftBuf (static_cast<size_t> (fftSize) * 2);
        std::vector<float> deltaPadded (static_cast<size_t> (paddedLen));

        // Storage for full frame spectra only when repairInterpolate needs clean neighbor frames
        std::vector<float> magGrid;
        std::vector<float> reGrid, imGrid;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float* src = inChannels[ch];
            float* dst = outChannels[ch];
            if (src == nullptr || dst == nullptr)
            {
                rep.error = "Missing audio channel pointer.";
                return rep;
            }

            std::fill (deltaPadded.begin(), deltaPadded.end(), 0.0f);

            if (effectiveOp == Operation::repairInterpolate)
            {
                // Analyze neighborhood frames around [firstActiveFrame - 4, lastActiveFrame + 4]
                const int fStart = std::max (0, mask.firstActiveFrame - 4);
                const int fEnd = std::min (numFrames - 1, mask.lastActiveFrame + 4);
                const int spanFrames = fEnd - fStart + 1;
                magGrid.assign (static_cast<size_t> (spanFrames) * static_cast<size_t> (numBins), 0.0f);
                reGrid.assign (static_cast<size_t> (spanFrames) * static_cast<size_t> (numBins), 0.0f);
                imGrid.assign (static_cast<size_t> (spanFrames) * static_cast<size_t> (numBins), 0.0f);

                for (int lf = 0; lf < spanFrames; ++lf)
                {
                    if ((lf & 15) == 0 && cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                    {
                        rep.cancelled = true;
                        rep.error = "Spectral repair cancelled.";
                        return rep;
                    }
                    const int f = fStart + lf;
                    const int base = f * hopSize;
                    for (int n = 0; n < fftSize; ++n)
                    {
                        fftBuf[static_cast<size_t> (2 * n)] = readReflected (src, numSamples, pad, base + n) * win[static_cast<size_t> (n)];
                        fftBuf[static_cast<size_t> (2 * n + 1)] = 0.0f;
                    }
                    spectrum::fft (fftBuf, fftSize);
                    for (int k = 0; k < numBins; ++k)
                    {
                        const float re = fftBuf[static_cast<size_t> (2 * k)];
                        const float im = fftBuf[static_cast<size_t> (2 * k + 1)];
                        const size_t idx = static_cast<size_t> (lf) * static_cast<size_t> (numBins) + static_cast<size_t> (k);
                        reGrid[idx] = re;
                        imGrid[idx] = im;
                        magGrid[idx] = std::hypot (re, im);
                    }
                }

                // Synthesize ONLY the spectral delta (repaired - original) for active frames
                for (int f = mask.firstActiveFrame; f <= mask.lastActiveFrame; ++f)
                {
                    if ((f & 15) == 0 && cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                    {
                        rep.cancelled = true;
                        rep.error = "Spectral repair cancelled.";
                        return rep;
                    }
                    const int lf = f - fStart;
                    std::fill (fftBuf.begin(), fftBuf.end(), 0.0f);
                    bool anyDiff = false;

                    for (int k = 0; k < numBins; ++k)
                    {
                        const float m = mask.values[static_cast<size_t> (f) * static_cast<size_t> (numBins) + static_cast<size_t> (k)];
                        if (m <= 1.0e-5f)
                            continue;

                        // Find nearest clean time neighbors (before & after)
                        int fL = -1, fR = -1;
                        for (int q = f - 1; q >= fStart; --q)
                            if (mask.values[static_cast<size_t> (q) * static_cast<size_t> (numBins) + static_cast<size_t> (k)] < 0.05f) { fL = q; break; }
                        for (int q = f + 1; q <= fEnd; ++q)
                            if (mask.values[static_cast<size_t> (q) * static_cast<size_t> (numBins) + static_cast<size_t> (k)] < 0.05f) { fR = q; break; }

                        // Find nearest clean frequency neighbors (below & above)
                        int kLo = -1, kHi = -1;
                        for (int q = k - 1; q >= std::max (0, k - 24); --q)
                            if (mask.values[static_cast<size_t> (f) * static_cast<size_t> (numBins) + static_cast<size_t> (q)] < 0.05f) { kLo = q; break; }
                        for (int q = k + 1; q <= std::min (numBins - 1, k + 24); ++q)
                            if (mask.values[static_cast<size_t> (f) * static_cast<size_t> (numBins) + static_cast<size_t> (q)] < 0.05f) { kHi = q; break; }

                        double wSum = 0.0, magSum = 0.0;
                        auto addSample = [&] (int frameIdx, int binIdx, double weight)
                        {
                            const size_t sIdx = static_cast<size_t> (frameIdx - fStart) * static_cast<size_t> (numBins) + static_cast<size_t> (binIdx);
                            wSum += weight;
                            magSum += weight * static_cast<double> (magGrid[sIdx]);
                        };
                        if (fL >= 0) addSample (fL, k, 1.5 / static_cast<double> (std::max (1, f - fL)));
                        if (fR >= 0) addSample (fR, k, 1.5 / static_cast<double> (std::max (1, fR - f)));
                        if (kLo >= 0) addSample (f, kLo, 1.0 / static_cast<double> (std::max (1, k - kLo)));
                        if (kHi >= 0) addSample (f, kHi, 1.0 / static_cast<double> (std::max (1, kHi - k)));

                        const size_t curIdx = static_cast<size_t> (lf) * static_cast<size_t> (numBins) + static_cast<size_t> (k);
                        const float origRe = reGrid[curIdx];
                        const float origIm = imGrid[curIdx];
                        const float origMag = magGrid[curIdx];
                        const float targetMag = wSum > 0.0 ? static_cast<float> (magSum / wSum) : (origMag * 0.05f);

                        // Blend magnitude smoothly via feathered mask `m` while preserving clean phase direction
                        const float newMag = origMag * (1.0f - m) + targetMag * m;
                        const float scale = origMag > 1.0e-9f ? (newMag / origMag) : 0.0f;
                        const float dRe = origRe * (scale - 1.0f);
                        const float dIm = origIm * (scale - 1.0f);

                        fftBuf[static_cast<size_t> (2 * k)] = dRe;
                        fftBuf[static_cast<size_t> (2 * k + 1)] = dIm;
                        if (k > 0 && k < fftSize / 2)
                        {
                            const int mirror = fftSize - k;
                            fftBuf[static_cast<size_t> (2 * mirror)] = dRe;
                            fftBuf[static_cast<size_t> (2 * mirror + 1)] = -dIm;
                        }
                        anyDiff = true;
                    }

                    if (! anyDiff)
                        continue;

                    ifft (fftBuf, fftSize);
                    const int base = f * hopSize;
                    for (int n = 0; n < fftSize; ++n)
                        deltaPadded[static_cast<size_t> (base + n)] += fftBuf[static_cast<size_t> (2 * n)] * win[static_cast<size_t> (n)] * colaScale;
                }
            }
            else
            {
                // Attenuate or Isolate via exact spectral delta OLA
                const int fStart = (effectiveOp == Operation::isolate) ? 0 : mask.firstActiveFrame;
                const int fEnd   = (effectiveOp == Operation::isolate) ? (numFrames - 1) : mask.lastActiveFrame;

                for (int f = fStart; f <= fEnd; ++f)
                {
                    if ((f & 15) == 0 && cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                    {
                        rep.cancelled = true;
                        rep.error = "Spectral repair cancelled.";
                        return rep;
                    }
                    const int base = f * hopSize;
                    for (int n = 0; n < fftSize; ++n)
                    {
                        fftBuf[static_cast<size_t> (2 * n)] = readReflected (src, numSamples, pad, base + n) * win[static_cast<size_t> (n)];
                        fftBuf[static_cast<size_t> (2 * n + 1)] = 0.0f;
                    }
                    spectrum::fft (fftBuf, fftSize);

                    bool anyDiff = false;
                    for (int k = 0; k < numBins; ++k)
                    {
                        const float m = mask.values[static_cast<size_t> (f) * static_cast<size_t> (numBins) + static_cast<size_t> (k)];
                        float gain = 1.0f;
                        if (effectiveOp == Operation::attenuate)
                            gain = 1.0f - m * (1.0f - attenLin);
                        else // isolate: keep selection at unity, suppress outside to attenLin
                            gain = attenLin + m * (1.0f - attenLin);

                        const float dg = gain - 1.0f;
                        const float dRe = fftBuf[static_cast<size_t> (2 * k)] * dg;
                        const float dIm = fftBuf[static_cast<size_t> (2 * k + 1)] * dg;
                        fftBuf[static_cast<size_t> (2 * k)] = dRe;
                        fftBuf[static_cast<size_t> (2 * k + 1)] = dIm;
                        if (k > 0 && k < fftSize / 2)
                        {
                            const int mirror = fftSize - k;
                            fftBuf[static_cast<size_t> (2 * mirror)] = dRe;
                            fftBuf[static_cast<size_t> (2 * mirror + 1)] = -dIm;
                        }
                        if (std::abs (dg) > 1.0e-6f)
                            anyDiff = true;
                    }
                    if (! anyDiff)
                        continue;

                    ifft (fftBuf, fftSize);
                    for (int n = 0; n < fftSize; ++n)
                        deltaPadded[static_cast<size_t> (base + n)] += fftBuf[static_cast<size_t> (2 * n)] * win[static_cast<size_t> (n)] * colaScale;
                }
            }

            // Write output aligned sample-for-sample with input
            for (int i = 0; i < numSamples; ++i)
            {
                const float dry = safeSample (src[i]);
                const float d = safeSample (deltaPadded[static_cast<size_t> (pad + i)]);
                dst[i] = wantRemoved ? (-d) : (dry + d);
            }

            // Compute summary metrics on channel 0
            if (ch == 0)
            {
                const double tLo = std::clamp (std::min (request.selection.startSec, request.selection.endSec), 0.0, durationSec);
                const double tHi = std::clamp (std::max (request.selection.startSec, request.selection.endSec), 0.0, durationSec);
                const int s0 = std::clamp (static_cast<int> (std::lround (tLo * sampleRate)), 0, numSamples);
                const int s1 = std::clamp (static_cast<int> (std::lround (tHi * sampleRate)), s0, numSamples);
                if (s1 > s0)
                {
                    const float beforeDb = rangeRmsDb (src, s0, s1);
                    const float afterDb = rangeRmsDb (dst, s0, s1);
                    rep.selectedAttenuationDb = beforeDb - afterDb;
                }

                // Measure max change well outside the feathered selection window
                const int guard = static_cast<int> (std::ceil (request.selection.featherTimeMs * 0.001 * sampleRate)) + fftSize;
                float maxOutDelta = 0.0f;
                for (int i = 0; i < std::max (0, s0 - guard); ++i)
                    maxOutDelta = std::max (maxOutDelta, std::abs (dst[i] - safeSample (src[i])));
                for (int i = std::min (numSamples, s1 + guard); i < numSamples; ++i)
                    maxOutDelta = std::max (maxOutDelta, std::abs (dst[i] - safeSample (src[i])));
                rep.outsideMaxDeltaDb = linToDb (maxOutDelta);

                // Measure boundary step continuity across selection start & end (10 ms windows)
                const int bWin = std::max (64, static_cast<int> (std::lround (0.010 * sampleRate)));
                float maxStep = 0.0f;
                if (s0 >= bWin && s0 + bWin <= numSamples)
                    maxStep = std::max (maxStep, std::abs (rangeRmsDb (dst, s0 - bWin, s0) - rangeRmsDb (dst, s0, s0 + bWin)));
                if (s1 >= bWin && s1 + bWin <= numSamples)
                    maxStep = std::max (maxStep, std::abs (rangeRmsDb (dst, s1 - bWin, s1) - rangeRmsDb (dst, s1, s1 + bWin)));
                rep.boundaryStepDb = maxStep;
            }
        }

        rep.ok = true;
        rep.channelsProcessed = numChannels;
        rep.samplesProcessed = numSamples;
        rep.maskedBinsCount = mask.nonZeroBins;
        return rep;
    }

    // =========================================================================
    SpectrogramGrid computeSpectrogram (const float* monoOrLeft, const float* right,
                                        int numSamples, double sampleRate,
                                        double viewStartSec, double viewEndSec,
                                        float minHz, float maxHz,
                                        int width, int height,
                                        const std::atomic<bool>* cancelFlag)
    {
        SpectrogramGrid grid;
        if (monoOrLeft == nullptr || numSamples <= 0 || sampleRate <= 8000.0 || width <= 0 || height <= 0)
            return grid;

        const double dur = static_cast<double> (numSamples) / sampleRate;
        const double t0 = std::clamp (viewStartSec, 0.0, dur);
        const double t1 = std::clamp (viewEndSec, t0 + 1.0e-4, std::max (t0 + 1.0e-4, dur));
        const float loHz = std::clamp (minHz, kMinHzFloor, static_cast<float> (sampleRate * 0.48));
        const float hiHz = std::clamp (maxHz, loHz + 10.0f, static_cast<float> (sampleRate * 0.5));

        grid.width = width;
        grid.height = height;
        grid.startSec = t0;
        grid.endSec = t1;
        grid.minHz = loHz;
        grid.maxHz = hiHz;
        grid.db.assign (static_cast<size_t> (width) * static_cast<size_t> (height), -96.0f);

        constexpr int specFft = 1024;
        constexpr int specBins = specFft / 2 + 1;
        static const std::vector<float> hann = []
        {
            std::vector<float> w (specFft);
            for (int i = 0; i < specFft; ++i)
                w[static_cast<size_t> (i)] = 0.5f * (1.0f - std::cos (2.0f * kPi * static_cast<float> (i) / static_cast<float> (specFft)));
            return w;
        }();

        // Precompute log-frequency bin ranges per display row
        std::vector<int> rowBinLo (static_cast<size_t> (height));
        std::vector<int> rowBinHi (static_cast<size_t> (height));
        const double hzPerBin = sampleRate / static_cast<double> (specFft);
        for (int y = 0; y < height; ++y)
        {
            const float nyTop = static_cast<float> (y) / static_cast<float> (height);
            const float nyBot = static_cast<float> (y + 1) / static_cast<float> (height);
            const float hzHi = normYToHz (nyTop, loHz, hiHz);
            const float hzLo = normYToHz (nyBot, loHz, hiHz);
            const int bLo = std::clamp (static_cast<int> (std::floor (hzLo / hzPerBin)), 0, specBins - 1);
            const int bHi = std::clamp (static_cast<int> (std::ceil (hzHi / hzPerBin)), bLo, specBins - 1);
            rowBinLo[static_cast<size_t> (y)] = bLo;
            rowBinHi[static_cast<size_t> (y)] = bHi;
        }

        std::vector<float> fftBuf (specFft * 2);
        std::vector<float> binMagDb (specBins);
        const float normScale = 2.0f / (static_cast<float> (specFft) * 0.5f); // Hann coherent gain = 0.5

        for (int x = 0; x < width; ++x)
        {
            if ((x & 31) == 0 && cancelFlag != nullptr && cancelFlag->load (std::memory_order_relaxed))
                return {};

            const double frac = width > 1 ? static_cast<double> (x) / static_cast<double> (width - 1) : 0.0;
            const double sec = t0 + frac * (t1 - t0);
            const int center = static_cast<int> (std::lround (sec * sampleRate));
            const int start = center - specFft / 2;

            for (int n = 0; n < specFft; ++n)
            {
                const int idx = start + n;
                float s = 0.0f;
                if (idx >= 0 && idx < numSamples)
                {
                    const float l = safeSample (monoOrLeft[idx]);
                    const float r = right != nullptr ? safeSample (right[idx]) : l;
                    s = 0.5f * (l + r);
                }
                fftBuf[static_cast<size_t> (2 * n)] = s * hann[static_cast<size_t> (n)];
                fftBuf[static_cast<size_t> (2 * n + 1)] = 0.0f;
            }
            spectrum::fft (fftBuf, specFft);

            for (int k = 0; k < specBins; ++k)
            {
                const float mag = std::hypot (fftBuf[static_cast<size_t> (2 * k)], fftBuf[static_cast<size_t> (2 * k + 1)]) * normScale;
                binMagDb[static_cast<size_t> (k)] = linToDb (mag);
            }

            for (int y = 0; y < height; ++y)
            {
                float peak = -96.0f;
                for (int b = rowBinLo[static_cast<size_t> (y)]; b <= rowBinHi[static_cast<size_t> (y)]; ++b)
                    peak = std::max (peak, binMagDb[static_cast<size_t> (b)]);
                grid.db[static_cast<size_t> (y) * static_cast<size_t> (width) + static_cast<size_t> (x)] = peak;
            }
        }
        return grid;
    }
}
