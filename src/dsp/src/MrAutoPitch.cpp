#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/PitchDetector.h>
#include <ms/dsp/Spectrum.h>

#include "Glide.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>
#include <vector>

namespace ms::dsp::mrAutoPitch
{
    namespace
    {
        constexpr double twoPi = 2.0 * std::numbers::pi;
        constexpr int analysisHopSamples = 256;

        // 0: Chromatic, 1: Major, 2: Minor, 3: Pent Major, 4: Pent Minor, 5: Custom (unused here), 6: Harmonic Minor
        constexpr std::array<std::uint16_t, 7> baseScaleMasks {
            0b111111111111u,   // 0: Chromatic (all 12)
            0b101010110101u,   // 1: Major          (0,2,4,5,7,9,11)
            0b010110101101u,   // 2: Natural Minor  (0,2,3,5,7,8,10)
            0b001010010101u,   // 3: Pent Major     (0,2,4,7,9)
            0b010010101001u,   // 4: Pent Minor     (0,3,5,7,10)
            0b111111111111u,   // 5: Custom fallback
            0b100110101101u    // 6: Harmonic Minor (0,2,3,5,7,8,11)
        };

        // Pack LinkedSongKey into one lock-free uint32_t:
        // bits 0..11: 12-bit allowed pitch-class mask
        // bits 12..15: tonic (0..11)
        // bits 16..19: modeId (0..9)
        // bit 20: hasSongKey (0 or 1)
        constexpr std::uint32_t packLinkedSongKey (bool hasKey, int tonic, int modeId, std::uint16_t mask) noexcept
        {
            const std::uint32_t m = static_cast<std::uint32_t> (mask & 0x0FFFu);
            const std::uint32_t t = static_cast<std::uint32_t> (((tonic % 12) + 12) % 12);
            const std::uint32_t md = static_cast<std::uint32_t> (std::clamp (modeId, 0, 15));
            const std::uint32_t hk = hasKey ? 1u : 0u;
            return m | (t << 12u) | (md << 16u) | (hk << 20u);
        }

        constexpr LinkedSongKey unpackLinkedSongKey (std::uint32_t packed) noexcept
        {
            LinkedSongKey out;
            out.mask = static_cast<std::uint16_t> (packed & 0x0FFFu);
            if (out.mask == 0)
                out.mask = 0x0FFFu;
            out.tonic = static_cast<int> ((packed >> 12u) & 0x0Fu) % 12;
            out.modeId = static_cast<int> ((packed >> 16u) & 0x0Fu);
            out.hasSongKey = ((packed >> 20u) & 1u) != 0;
            return out;
        }

        void legacyVoiceRangeBounds (int rangeChoice, double& minHz, double& maxHz) noexcept
        {
            switch (rangeChoice)
            {
                case 1:  minHz = 65.0;  maxHz = 550.0;  break;   // Low
                case 2:  minHz = 110.0; maxHz = 900.0;  break;   // Mid
                case 3:  minHz = 180.0; maxHz = 1600.0; break;   // High
                default: minHz = 65.0;  maxHz = 1400.0; break;   // Auto
            }
        }

        /** Fast unvoiced/sibilant detector: returns true when the frame looks like a breath,
            unvoiced consonant ('S', 'T', 'F', 'SH'), or plosive noise burst. */
        bool isLikelyUnvoicedSibilant (const float* x, int n, double sr) noexcept
        {
            if (x == nullptr || n < 64)
                return true;
            int zcr = 0;
            double totalEnergy = 0.0;
            double hfEnergy = 0.0;
            float prev = x[0];
            for (int i = 1; i < n; ++i)
            {
                const float cur = x[i];
                if ((cur >= 0.0f && prev < 0.0f) || (cur < 0.0f && prev >= 0.0f))
                    ++zcr;
                totalEnergy += static_cast<double> (cur) * static_cast<double> (cur);
                const double diff = static_cast<double> (cur - prev);
                hfEnergy += diff * diff;
                prev = cur;
            }
            if (totalEnergy < 1.0e-10)
                return true;
            const double zcrHz = static_cast<double> (zcr) * sr / (2.0 * static_cast<double> (n));
            const double hfRatio = hfEnergy / totalEnergy;
            // Sibilants ('S'/'SH') and unvoiced bursts have high zero-crossing rate (> 3.2 kHz) and strong HF diff energy.
            return zcrHz > 3200.0 && hfRatio > 0.65;
        }

        /** Compact stereo peaking biquad for zero-latency vocal-tract formant shaping (Stage C3).
            Preallocated inline, zero allocations in process(), smooth gain updates. */
        struct FormantBiquad
        {
            double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
            double z1L = 0.0, z2L = 0.0, z1R = 0.0, z2R = 0.0;
            float smoothedDb = 0.0f;

            void reset() noexcept
            {
                z1L = z2L = z1R = z2R = 0.0;
                smoothedDb = 0.0f;
                b0 = 1.0; b1 = b2 = a1 = a2 = 0.0;
            }

            void setPeak (double sr, double freqHz, double q, float targetDb) noexcept
            {
                smoothedDb += (targetDb - smoothedDb) * 0.25f;
                if (std::fabs (smoothedDb) < 0.02f)
                {
                    b0 = 1.0; b1 = b2 = a1 = a2 = 0.0;
                    return;
                }
                const double f = std::clamp (freqHz, 80.0, sr * 0.42);
                const double w0 = twoPi * f / sr;
                const double cw = std::cos (w0);
                const double sw = std::sin (w0);
                const double A = std::pow (10.0, static_cast<double> (smoothedDb) / 40.0);
                const double alpha = sw / (2.0 * std::max (0.4, q));
                const double invA0 = 1.0 / (1.0 + alpha / A);
                b0 = (1.0 + alpha * A) * invA0;
                b1 = (-2.0 * cw) * invA0;
                b2 = (1.0 - alpha * A) * invA0;
                a1 = (-2.0 * cw) * invA0;
                a2 = (1.0 - alpha / A) * invA0;
            }

            inline void processSample (float& l, float& r) noexcept
            {
                const double inL = static_cast<double> (l);
                const double outL = b0 * inL + z1L;
                z1L = b1 * inL - a1 * outL + z2L;
                z2L = b2 * inL - a2 * outL;
                l = static_cast<float> (outL);

                const double inR = static_cast<double> (r);
                const double outR = b0 * inR + z1R;
                z1R = b1 * inR - a1 * outR + z2R;
                z2R = b2 * inR - a2 * outR;
                r = static_cast<float> (outR);
            }
        };

        struct RingBuf
        {
            std::vector<float> data;
            int mask = 0;
            int writePos = 0;

            void allocate (int minSize)
            {
                int sz = 256;
                while (sz < minSize)
                    sz <<= 1;
                data.assign (static_cast<size_t> (sz), 0.0f);
                mask = sz - 1;
                writePos = 0;
            }

            void clear() noexcept
            {
                std::fill (data.begin(), data.end(), 0.0f);
                writePos = 0;
            }

            inline void push (float x) noexcept
            {
                data[static_cast<size_t> (writePos)] = x;
                writePos = (writePos + 1) & mask;
            }

            [[nodiscard]] inline float readExact (int delaySamples) const noexcept
            {
                const int idx = (writePos - 1 - delaySamples) & mask;
                return data[static_cast<size_t> (idx)];
            }

            // 4-point Catmull-Rom cubic fractional read (`delaySamples >= 2.0`).
            [[nodiscard]] inline float readCubic (double delaySamples) const noexcept
            {
                const double maxD = static_cast<double> (mask - 3);
                const double d = std::clamp (delaySamples, 2.0, maxD);
                const int whole = static_cast<int> (d);
                const float f = static_cast<float> (d - static_cast<double> (whole));

                const int i1 = (writePos - 1 - whole) & mask;
                const int i0 = (i1 + 1) & mask;
                const int i2 = (i1 - 1) & mask;
                const int i3 = (i1 - 2) & mask;

                const float y0 = data[static_cast<size_t> (i0)];
                const float y1 = data[static_cast<size_t> (i1)];
                const float y2 = data[static_cast<size_t> (i2)];
                const float y3 = data[static_cast<size_t> (i3)];

                const float c0 = y1;
                const float c1 = 0.5f * (y2 - y0);
                const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                return ((c3 * f + c2) * f + c1) * f + c0;
            }

            void copyNewest (float* dest, int count) const noexcept
            {
                int pos = (writePos - count) & mask;
                for (int i = 0; i < count; ++i)
                {
                    dest[i] = data[static_cast<size_t> (pos)];
                    pos = (pos + 1) & mask;
                }
            }
        };

        class MrAutoPitchEffect final : public Effect
        {
        public:
            MrAutoPitchEffect() : Effect (EffectType::mrAutoPitch) {}

            [[nodiscard]] int latencySamples() const noexcept override
            {
                return reportedLatencySamples;
            }

            void setLinkedSongKey (bool hasKey, int tonic, int modeId, std::uint16_t mask) noexcept
            {
                linkedKeyPacked.store (packLinkedSongKey (hasKey, tonic, modeId, mask), std::memory_order_release);
            }

            [[nodiscard]] LinkedSongKey getLinkedSongKey() const noexcept
            {
                return unpackLinkedSongKey (linkedKeyPacked.load (std::memory_order_acquire));
            }

            void prepare (double sr, int) override
            {
                sampleRate = (std::isfinite (sr) && sr >= 22050.0) ? sr : 48000.0;
                // Vocal fundamental tracking down to 62 Hz (B1/Bass) -> compact 2048-smp window @ 48 kHz
                // Preserves bit-exact frameSize/halfWindow/fftSize/boundMaxLag for all legacy >= 65 Hz bounds.
                detector.prepare (sampleRate, 62.0);
                const int win = detector.windowSize();
                analysisFrame.assign (static_cast<size_t> (win), 0.0f);

                const int ringNeeded = std::max (win + 512, reportedLatencySamples * 4 + 512);
                bufL.allocate (ringNeeded);
                bufR.allocate (ringNeeded);
                bufMono.allocate (ringNeeded);
                wetMixGlide.prepare (sampleRate, 5.0f);
                outGainGlide.prepare (sampleRate, 6.0f);
                formantFftBuf.assign (static_cast<size_t> (formantFftSize * 2), 0.0f);
                formantEnvDb.assign (static_cast<size_t> (formantFftSize / 2 + 1), -60.0f);
                formantHann.resize (static_cast<size_t> (formantFftSize));
                for (int i = 0; i < formantFftSize; ++i)
                    formantHann[static_cast<size_t> (i)] = static_cast<float> (0.5 - 0.5 * std::cos (twoPi * static_cast<double> (i) / static_cast<double> (formantFftSize - 1)));
                reset();
            }

            void reset() noexcept override
            {
                bufL.clear();
                bufR.clear();
                bufMono.clear();
                std::fill (analysisFrame.begin(), analysisFrame.end(), 0.0f);
                for (auto& bq : formantBands)
                    bq.reset();
                wetMixGlide.reset();
                outGainGlide.reset();
                samplesSinceHop = 0;
                totalSamples = 0;
                pitchPhase = 0.0;
                grainWinSamples = 480.0;
                currentShiftCents = 0.0f;
                wantedShiftCents = 0.0f;
                lastTargetMidi = -1;
                transitionHoldSamples = 0;
                voicedState = false;
                lastConfidence = 0.0f;
                lastDetectedMidi = -1.0f;
                lastDetectedHz = 0.0f;
                lastRefHz = 440.0f;
                prevHopMidi = -1.0;
                slowBaselineMidi = -1.0;
                sustainHoldSec = 0.0;
                octavePendingCount = 0;
                octavePendingMidi = -1.0;
                vibWrite = 0;
                vibCount = 0;
                vibHistory.fill (0.0f);
                vibratoScore = 0.0f;
                multiVoiceFrames = 0;
                traceWrite.store (0, std::memory_order_relaxed);
                traceTotal.store (0, std::memory_order_relaxed);
                for (auto& slot : traceRing)
                {
                    slot.voiced.store (false, std::memory_order_relaxed);
                    slot.inMidi.store (-1.0f, std::memory_order_relaxed);
                    slot.tgtMidi.store (-1.0f, std::memory_order_relaxed);
                }
                publishTelemetry (true, false, 0x0FFFu);
            }

            void process (float* left, float* right, int numSamples,
                          const float*, const float*, double) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;
                if (analysisFrame.empty())
                    return;

                // Resolve effective allowed-note mask atomically once at block boundary.
                const bool followSong = param (followSongKeyIndex) >= 0.5f;
                const LinkedSongKey linked = unpackLinkedSongKey (linkedKeyPacked.load (std::memory_order_acquire));

                std::uint16_t mask = 0x0FFFu;
                if (followSong)
                {
                    mask = linked.hasSongKey ? linked.mask : 0x0FFFu;
                }
                else
                {
                    const int keyRoot = std::clamp (static_cast<int> (std::lround (param (keyIndex))), 0, 11);
                    const int scaleCh = std::clamp (static_cast<int> (std::lround (param (scaleIndex))), 0, 6);
                    if (scaleCh == 5)
                    {
                        mask = 0;
                        for (int n = 0; n < 12; ++n)
                            if (param (noteBaseIndex + n) >= 0.5f)
                                mask |= static_cast<std::uint16_t> (1u << n);
                    }
                    else
                    {
                        mask = scaleMask (keyRoot, scaleCh);
                    }
                }
                if (mask == 0)
                    mask = 0x0FFFu;   // safety fallback: chromatic if user turned all 12 off

                const float retuneMs      = std::clamp (param (retuneMsIndex), 0.0f, 400.0f);
                const float strength      = std::clamp (param (strengthIndex), 0.0f, 1.0f);
                const float freeZoneCt    = std::clamp (param (toleranceIndex), 0.0f, 50.0f);
                const float slideProt     = std::clamp (param (smoothIndex), 0.0f, 1.0f);
                const float voicingGate   = std::clamp (param (voicingGateIndex), 0.2f, 0.9f);
                const double refHz        = std::clamp (static_cast<double> (param (refHzIndex)), 430.0, 450.0);
                const int voiceRange      = std::clamp (static_cast<int> (std::lround (param (voiceRangeIndex))), 0, 3);
                const int vocalProfile    = std::clamp (static_cast<int> (std::lround (param (vocalProfileIndex))), 0, 7);
                const float sustainRel    = std::clamp (param (sustainReleaseIndex), 0.0f, 1.0f);
                const float vibratoKeep     = std::clamp (param (vibratoKeepIndex), 0.0f, 1.0f);
                const float outputDb        = std::clamp (param (outputDbIndex), -12.0f, 12.0f);
                const bool formantPreserve  = param (formantPreserveIndex) >= 0.5f;
                const float formantShiftSt  = std::clamp (param (formantShiftIndex), -6.0f, 6.0f);
                const float targetOutGain   = std::fabs (outputDb) < 1.0e-4f ? 1.0f : std::pow (10.0f, outputDb / 20.0f);

                lastRefHz = static_cast<float> (refHz);

                double minHz = 65.0, maxHz = 1400.0;
                vocalRangeBoundsHz (voiceRange, vocalProfile, minHz, maxHz);

                const int winLen = static_cast<int> (analysisFrame.size());
                const double hopSec = static_cast<double> (analysisHopSamples) / sampleRate;
                constexpr double L = static_cast<double> (reportedLatencySamples);

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float inR = std::isfinite (right[i]) ? right[i] : 0.0f;

                    bufL.push (inL);
                    bufR.push (inR);
                    bufMono.push (0.5f * (inL + inR));
                    ++totalSamples;
                    ++samplesSinceHop;

                    if (samplesSinceHop >= analysisHopSamples && totalSamples >= winLen)
                    {
                        samplesSinceHop = 0;
                        bufMono.copyNewest (analysisFrame.data(), winLen);

                        // Fast sibilant / unvoiced breath protection
                        const bool sibilant = isLikelyUnvoicedSibilant (analysisFrame.data() + winLen - 512, 512, sampleRate);
                        double freqHz = 0.0;
                        float conf = 0.0f;
                        float rmsDb = -120.0f;
                        const bool ok = ! sibilant
                                        && detector.analyzeRawBounded (analysisFrame.data(), winLen, minHz, maxHz, freqHz, conf, rmsDb);
                        lastConfidence = ok ? conf : 0.0f;

                        // Non-blocking multi-voice / chordal input warning heuristic: loud signal with persistently low periodicity.
                        if (! sibilant && rmsDb > -28.0f && conf > 0.15f && conf < 0.45f)
                            multiVoiceFrames = std::min (multiVoiceFrames + 1, 60);
                        else
                            multiVoiceFrames = std::max (multiVoiceFrames - 1, 0);

                        if (ok && conf >= voicingGate && freqHz >= minHz && freqHz <= maxHz)
                        {
                            double midiFloat = 69.0 + 12.0 * std::log2 (freqHz / refHz);

                            // Octave-jump continuity guard: require 2 consecutive hops before accepting an exact ~12 st jump.
                            if (voicedState && prevHopMidi > 0.0)
                            {
                                const double deltaSt = std::fabs (midiFloat - prevHopMidi);
                                if (std::fabs (deltaSt - 12.0) < 0.75 && conf < 0.90f)
                                {
                                    if (octavePendingCount < 1)
                                    {
                                        octavePendingCount = 1;
                                        octavePendingMidi = midiFloat;
                                        midiFloat = prevHopMidi;
                                    }
                                    else
                                    {
                                        octavePendingCount = 0;
                                    }
                                }
                                else
                                {
                                    octavePendingCount = 0;
                                }
                            }
                            else
                            {
                                octavePendingCount = 0;
                            }

                            const double rateStPerSec = (voicedState && prevHopMidi > 0.0)
                                                            ? std::fabs (midiFloat - prevHopMidi) / std::max (1.0e-4, hopSec)
                                                            : 0.0;
                            prevHopMidi = midiFloat;
                            lastDetectedMidi = static_cast<float> (midiFloat);
                            lastDetectedHz = static_cast<float> (refHz * std::pow (2.0, (midiFloat - 69.0) / 12.0));
                            voicedState = true;

                            // Separate slow drift baseline (~180 ms LPF) from faster periodic vibrato (4..8.5 Hz).
                            // Snap immediately on intentional leaps (> 1.0 semitone) so real note changes stay crisp.
                            if (slowBaselineMidi < 0.0 || std::fabs (midiFloat - slowBaselineMidi) > 1.0)
                                slowBaselineMidi = midiFloat;
                            else
                            {
                                const double baseAlpha = 1.0 - std::exp (-hopSec / 0.18);
                                slowBaselineMidi += (midiFloat - slowBaselineMidi) * baseAlpha;
                            }
                            const float fastDevCents = static_cast<float> ((midiFloat - slowBaselineMidi) * 100.0);

                            // Quantize target note from the vibrato-averaged baseline when vibrato retention is active
                            // so natural vibrato troughs never flip the target back and forth to an adjacent semitone.
                            const double quantizeMidi = (vibratoKeep > 0.05f && std::fabs (midiFloat - slowBaselineMidi) < 0.75)
                                                            ? slowBaselineMidi
                                                            : midiFloat;

                            int bestMidi = static_cast<int> (std::lround (quantizeMidi));
                            double bestCost = 1.0e9;
                            const int center = static_cast<int> (std::floor (quantizeMidi));
                            for (int m = center - 12; m <= center + 12; ++m)
                            {
                                const int pc = ((m % 12) + 12) % 12;
                                if ((mask & static_cast<std::uint16_t> (1u << pc)) == 0)
                                    continue;
                                double dist = std::fabs (static_cast<double> (m) - quantizeMidi);
                                if (m == lastTargetMidi)
                                    dist = std::max (0.0, dist - 0.12);   // 12-cent hysteresis
                                if (dist < bestCost)
                                {
                                    bestCost = dist;
                                    bestMidi = m;
                                }
                            }

                            const bool noteChanged = (lastTargetMidi >= 0 && bestMidi != lastTargetMidi);
                            if (noteChanged)
                            {
                                transitionHoldSamples = static_cast<int> (0.065 * sampleRate);
                                sustainHoldSec = 0.0;
                                slowBaselineMidi = midiFloat;
                                vibCount = 0;
                            }
                            else
                            {
                                sustainHoldSec += hopSec;
                            }
                            lastTargetMidi = bestMidi;

                            vibHistory[static_cast<size_t> (vibWrite)] = fastDevCents;
                            vibWrite = (vibWrite + 1) % static_cast<int> (vibHistory.size());
                            vibCount = std::min (vibCount + 1, static_cast<int> (vibHistory.size()));

                            // Estimate periodic vibrato score over the last ~350 ms window (~65 hops @ 48 kHz).
                            vibratoScore = 0.0f;
                            if (vibCount >= 24)
                            {
                                int crossings = 0;
                                float peakAbs = 0.0f;
                                float prevV = 0.0f;
                                const int span = std::min (vibCount, static_cast<int> (vibHistory.size()));
                                const int startIdx = (vibWrite - span + static_cast<int> (vibHistory.size())) % static_cast<int> (vibHistory.size());
                                for (int k = 0; k < span; ++k)
                                {
                                    const float v = vibHistory[static_cast<size_t> ((startIdx + k) % static_cast<int> (vibHistory.size()))];
                                    peakAbs = std::max (peakAbs, std::fabs (v));
                                    if (k > 0 && ((v >= 0.0f && prevV < 0.0f) || (v < 0.0f && prevV >= 0.0f)))
                                        ++crossings;
                                    prevV = v;
                                }
                                const double winDurSec = static_cast<double> (span) * hopSec;
                                const double estRateHz = static_cast<double> (crossings) / (2.0 * std::max (0.05, winDurSec));
                                if (estRateHz >= 3.5 && estRateHz <= 9.0 && peakAbs >= 6.0f && peakAbs <= 75.0f)
                                    vibratoScore = std::clamp ((peakAbs - 5.0f) / 15.0f, 0.0f, 1.0f);
                            }

                            // Target error: preserve detected periodic vibrato while correcting slow drift & pitch offset.
                            const double rawErrCents = (static_cast<double> (bestMidi) - midiFloat) * 100.0;
                            const double vibPreserveCents = static_cast<double> (fastDevCents) * static_cast<double> (vibratoKeep * vibratoScore);
                            const double errAfterVib = rawErrCents + vibPreserveCents;

                            // Smooth soft-knee Free Zone blend across boundary (avoids deadband chatter).
                            const double absErr = std::fabs (errAfterVib);
                            const double fz = static_cast<double> (freeZoneCt);
                            double adjCents = 0.0;
                            if (fz <= 0.01)
                            {
                                adjCents = errAfterVib;
                            }
                            else if (absErr > fz)
                            {
                                const double over = absErr - fz;
                                const double knee = std::min (6.0, fz * 0.5);
                                const double blended = (knee > 0.01 && over < knee)
                                                           ? (over * over / (2.0 * knee))
                                                           : (over - 0.5 * knee);
                                adjCents = std::copysign (blended, errAfterVib);
                            }

                            // Sustain release: relax correction gently on established long vowels (> 0.25 s).
                            double effStrength = static_cast<double> (strength);
                            if (sustainRel > 0.001f && sustainHoldSec > 0.25)
                            {
                                const double holdRamp = std::min (1.0, (sustainHoldSec - 0.25) / 0.65);
                                effStrength *= (1.0 - 0.55 * static_cast<double> (sustainRel) * holdRamp);
                            }

                            wantedShiftCents = static_cast<float> (std::clamp (adjCents * effStrength, -600.0, 600.0));

                            // Slide protection: slow retune transiently during intentional pitch glides (> 10 st/s).
                            if (slideProt > 0.01f && rateStPerSec > 10.0)
                                slideExtraMs = static_cast<float> (std::min (180.0, (rateStPerSec - 10.0) * 6.0) * static_cast<double> (slideProt));
                            else
                                slideExtraMs *= 0.7f;

                            // Pitch-synchronous grain window = integer multiple of T0 inside [240, 700] (< L = 768)
                            const double t0 = sampleRate / freqHz;
                            const double k = std::max (1.0, std::floor (680.0 / std::max (20.0, t0)));
                            const double targetWin = std::clamp (k * t0, 240.0, 700.0);
                            grainWinSamples += (targetWin - grainWinSamples) * 0.25;

                            // Stage C3: Update 4-band spectral-envelope formant compensator (zero allocations).
                            const double pitchRatio = std::pow (2.0, static_cast<double> (currentShiftCents) / 1200.0);
                            const double formantShiftRatio = std::pow (2.0, static_cast<double> (formantShiftSt) / 12.0);
                            const double desiredFormantRatio = (formantPreserve ? 1.0 : pitchRatio) * formantShiftRatio;
                            const double netFormantSt = 12.0 * std::log2 (std::max (0.25, desiredFormantRatio / std::max (0.25, pitchRatio)));
                            if (std::fabs (netFormantSt) >= 0.08 && winLen >= formantFftSize)
                            {
                                const float* recent = analysisFrame.data() + (winLen - formantFftSize);
                                for (int kIdx = 0; kIdx < formantFftSize; ++kIdx)
                                {
                                    formantFftBuf[static_cast<size_t> (kIdx * 2)] = recent[kIdx] * formantHann[static_cast<size_t> (kIdx)];
                                    formantFftBuf[static_cast<size_t> (kIdx * 2 + 1)] = 0.0f;
                                }
                                spectrum::fft (formantFftBuf, formantFftSize);
                                const int halfBins = formantFftSize / 2;
                                for (int b = 0; b <= halfBins; ++b)
                                {
                                    const float re = formantFftBuf[static_cast<size_t> (b * 2)];
                                    const float im = formantFftBuf[static_cast<size_t> (b * 2 + 1)];
                                    const float mag = std::sqrt (re * re + im * im) + 1.0e-6f;
                                    formantEnvDb[static_cast<size_t> (b)] = 20.0f * std::log10 (mag);
                                }
                                auto sampleEnvDb = [&] (double hz) noexcept -> float
                                {
                                    const double bin = std::clamp (hz * static_cast<double> (formantFftSize) / sampleRate, 1.0, static_cast<double> (halfBins - 2));
                                    const int c = static_cast<int> (std::lround (bin));
                                    float acc = 0.0f, wSum = 0.0f;
                                    for (int d = -3; d <= 3; ++d)
                                    {
                                        const int bi = std::clamp (c + d, 1, halfBins);
                                        const float w = 4.0f - static_cast<float> (std::abs (d));
                                        acc += formantEnvDb[static_cast<size_t> (bi)] * w;
                                        wSum += w;
                                    }
                                    return acc / std::max (1.0f, wSum);
                                };
                                static constexpr std::array<double, 4> kFormantHz { 550.0, 1350.0, 2600.0, 4100.0 };
                                static constexpr std::array<float, 4> kTiltWeights { -0.55f, -0.15f, 0.35f, 0.65f };
                                for (size_t b = 0; b < 4; ++b)
                                {
                                    const float envDiff = sampleEnvDb (kFormantHz[b] / desiredFormantRatio)
                                                          - sampleEnvDb (kFormantHz[b] / pitchRatio);
                                    const float tiltDb = formantShiftSt * kTiltWeights[b];
                                    const float gDb = std::clamp (0.65f * envDiff + tiltDb, -10.0f, 10.0f);
                                    formantBands[b].setPeak (sampleRate, kFormantHz[b], 1.15, gDb);
                                }
                            }
                            else
                            {
                                static constexpr std::array<double, 4> kFormantHz { 550.0, 1350.0, 2600.0, 4100.0 };
                                for (size_t b = 0; b < 4; ++b)
                                    formantBands[b].setPeak (sampleRate, kFormantHz[b], 1.15, 0.0f);
                            }

                            pushTrace (true, static_cast<float> (midiFloat),
                                       static_cast<float> (midiFloat + static_cast<double> (currentShiftCents) * 0.01));
                        }
                        else
                        {
                            voicedState = false;
                            lastDetectedMidi = -1.0f;
                            lastDetectedHz = 0.0f;
                            wantedShiftCents = 0.0f;
                            sustainHoldSec = 0.0;
                            slideExtraMs = 0.0f;
                            vibratoScore = 0.0f;
                            static constexpr std::array<double, 4> kFormantHz { 550.0, 1350.0, 2600.0, 4100.0 };
                            for (size_t b = 0; b < 4; ++b)
                                formantBands[b].setPeak (sampleRate, kFormantHz[b], 1.15, 0.0f);
                            pushTrace (false, -1.0f, -1.0f);
                        }
                    }

                    // Smooth correction shift with Retune Time + Slide Protection
                    float effMs = std::max (1.0f, retuneMs + slideExtraMs);
                    if (transitionHoldSamples > 0)
                    {
                        --transitionHoldSamples;
                        effMs += slideProt * 45.0f;
                    }
                    const float shiftCoef = static_cast<float> (1.0 - std::exp (-1.0 / std::max (1.0, static_cast<double> (effMs) * 0.001 * sampleRate)));
                    currentShiftCents += (wantedShiftCents - currentShiftCents) * shiftCoef;
                    if (std::fabs (currentShiftCents) < 0.01f && std::fabs (wantedShiftCents) < 0.01f)
                        currentShiftCents = 0.0f;

                    const float dryL = bufL.readExact (reportedLatencySamples);
                    const float dryR = bufR.readExact (reportedLatencySamples);
                    const float gOut = outGainGlide.next (targetOutGain);

                    const float targetWet = ((strength <= 1.0e-4f && std::fabs (formantShiftSt) < 0.05f)
                                             || (! voicedState && std::fabs (currentShiftCents) < 0.1f && std::fabs (formantShiftSt) < 0.05f))
                                                ? 0.0f
                                                : 1.0f;
                    const float wetAmt = wetMixGlide.next (targetWet);

                    if (wetAmt <= 1.0e-6f)
                    {
                        // Exact bit-transparent latency-aligned dry passthrough (when Output Trim == 0 dB)
                        left[i]  = dryL * gOut;
                        right[i] = dryR * gOut;
                        continue;
                    }

                    const double ratio = std::pow (2.0, static_cast<double> (currentShiftCents) / 1200.0);
                    const double win = grainWinSamples;
                    pitchPhase += (1.0 - ratio) / win;
                    pitchPhase -= std::floor (pitchPhase);

                    const double pA = pitchPhase;
                    double pB = pitchPhase + 0.5;
                    if (pB >= 1.0) pB -= 1.0;

                    const float wA = static_cast<float> (0.5 - 0.5 * std::cos (twoPi * pA));
                    const float wB = 1.0f - wA;

                    // Centered around exact latency L: delay ranges [L - 0.5*win, L + 0.5*win]
                    const double dA = L - 0.5 * win + pA * win;
                    const double dB = L - 0.5 * win + pB * win;

                    float shL = bufL.readCubic (dA) * wA + bufL.readCubic (dB) * wB;
                    float shR = bufR.readCubic (dA) * wA + bufR.readCubic (dB) * wB;

                    // Apply zero-latency spectral-envelope formant shaping on voiced shifted audio.
                    for (auto& bq : formantBands)
                        bq.processSample (shL, shR);

                    left[i]  = (dryL + (shL - dryL) * wetAmt) * gOut;
                    right[i] = (dryR + (shR - dryR) * wetAmt) * gOut;
                }

                publishTelemetry (followSong, linked.hasSongKey, mask);
            }

            [[nodiscard]] Telemetry telemetry() const noexcept
            {
                Telemetry t;
                // Lock-free coherent read across the double-buffered atomic snapshot slots.
                for (int attempt = 0; attempt < 4; ++attempt)
                {
                    const std::uint64_t seqBefore = telemetrySeq.load (std::memory_order_acquire);
                    const auto& slot = telemetrySlots[static_cast<size_t> (seqBefore & 1u)];
                    t.voiced            = slot.voiced.load (std::memory_order_relaxed);
                    t.followingSongKey  = slot.followSong.load (std::memory_order_relaxed);
                    t.songKeyAssigned   = slot.songAssigned.load (std::memory_order_relaxed);
                    t.multiVoiceWarning = slot.multiWarn.load (std::memory_order_relaxed);
                    t.confidence        = slot.conf.load (std::memory_order_relaxed);
                    t.detectedMidi      = slot.detMidi.load (std::memory_order_relaxed);
                    t.detectedHz        = slot.detHz.load (std::memory_order_relaxed);
                    t.refHz             = slot.refHz.load (std::memory_order_relaxed);
                    t.targetMidi        = slot.tgtMidi.load (std::memory_order_relaxed);
                    t.appliedCents      = slot.applied.load (std::memory_order_relaxed);
                    t.vibratoScore      = slot.vibScore.load (std::memory_order_relaxed);
                    t.effectiveMask     = slot.effMask.load (std::memory_order_relaxed);
                    t.sequence          = seqBefore;
                    const std::uint64_t seqAfter = telemetrySeq.load (std::memory_order_acquire);
                    if (seqBefore == seqAfter)
                        break;
                }

                const int total = traceTotal.load (std::memory_order_relaxed);
                const int w = traceWrite.load (std::memory_order_relaxed);
                const int count = std::min (total, traceCapacity);
                t.traceCount = count;
                const int start = (w - count + traceCapacity) % traceCapacity;
                for (int i = 0; i < count; ++i)
                {
                    const auto& src = traceRing[static_cast<size_t> ((start + i) % traceCapacity)];
                    t.trace[static_cast<size_t> (i)] = {
                        src.voiced.load (std::memory_order_relaxed),
                        src.inMidi.load (std::memory_order_relaxed),
                        src.tgtMidi.load (std::memory_order_relaxed)
                    };
                }
                return t;
            }

        private:
            struct AtomicTraceSlot
            {
                std::atomic<bool>  voiced { false };
                std::atomic<float> inMidi { -1.0f };
                std::atomic<float> tgtMidi { -1.0f };
            };

            struct AtomicTelemetrySlot
            {
                std::atomic<bool>          voiced       { false };
                std::atomic<bool>          followSong   { true };
                std::atomic<bool>          songAssigned { false };
                std::atomic<bool>          multiWarn    { false };
                std::atomic<float>         conf         { 0.0f };
                std::atomic<float>         detMidi      { -1.0f };
                std::atomic<float>         detHz        { 0.0f };
                std::atomic<float>         refHz        { 440.0f };
                std::atomic<int>           tgtMidi      { -1 };
                std::atomic<float>         applied      { 0.0f };
                std::atomic<float>         vibScore     { 0.0f };
                std::atomic<std::uint16_t> effMask      { 0x0FFFu };
            };

            void pushTrace (bool voiced, float inMidi, float tgtMidi) noexcept
            {
                const int w = traceWrite.load (std::memory_order_relaxed);
                auto& slot = traceRing[static_cast<size_t> (w)];
                slot.voiced.store (voiced, std::memory_order_relaxed);
                slot.inMidi.store (inMidi, std::memory_order_relaxed);
                slot.tgtMidi.store (tgtMidi, std::memory_order_relaxed);
                traceWrite.store ((w + 1) % traceCapacity, std::memory_order_relaxed);
                const int prevTotal = traceTotal.load (std::memory_order_relaxed);
                if (prevTotal < traceCapacity)
                    traceTotal.store (prevTotal + 1, std::memory_order_relaxed);
            }

            void publishTelemetry (bool followSong, bool songAssigned, std::uint16_t effMask) noexcept
            {
                const std::uint64_t nextSeq = telemetrySeq.load (std::memory_order_relaxed) + 1u;
                auto& slot = telemetrySlots[static_cast<size_t> (nextSeq & 1u)];
                slot.voiced.store (voicedState, std::memory_order_relaxed);
                slot.followSong.store (followSong, std::memory_order_relaxed);
                slot.songAssigned.store (songAssigned, std::memory_order_relaxed);
                slot.multiWarn.store (multiVoiceFrames >= 18, std::memory_order_relaxed);
                slot.conf.store (lastConfidence, std::memory_order_relaxed);
                slot.detMidi.store (voicedState ? lastDetectedMidi : -1.0f, std::memory_order_relaxed);
                slot.detHz.store (voicedState ? lastDetectedHz : 0.0f, std::memory_order_relaxed);
                slot.refHz.store (lastRefHz, std::memory_order_relaxed);
                slot.tgtMidi.store (voicedState ? lastTargetMidi : -1, std::memory_order_relaxed);
                slot.applied.store (currentShiftCents, std::memory_order_relaxed);
                slot.vibScore.store (vibratoScore, std::memory_order_relaxed);
                slot.effMask.store (effMask, std::memory_order_relaxed);
                telemetrySeq.store (nextSeq, std::memory_order_release);
            }

            double sampleRate = 48000.0;
            PitchDetector detector;
            std::vector<float> analysisFrame;
            RingBuf bufL, bufR, bufMono;
            static constexpr int formantFftSize = 512;
            std::vector<float> formantFftBuf;
            std::vector<float> formantEnvDb;
            std::vector<float> formantHann;
            std::array<FormantBiquad, 4> formantBands {};

            detail::Glide wetMixGlide;
            detail::Glide outGainGlide;

            int samplesSinceHop = 0;
            int totalSamples = 0;
            double pitchPhase = 0.0;
            double grainWinSamples = 480.0;
            float currentShiftCents = 0.0f;
            float wantedShiftCents = 0.0f;
            int lastTargetMidi = -1;
            int transitionHoldSamples = 0;
            bool voicedState = false;
            float lastConfidence = 0.0f;
            float lastDetectedMidi = -1.0f;
            float lastDetectedHz = 0.0f;
            float lastRefHz = 440.0f;

            double prevHopMidi = -1.0;
            double slowBaselineMidi = -1.0;
            double sustainHoldSec = 0.0;
            float slideExtraMs = 0.0f;
            int octavePendingCount = 0;
            double octavePendingMidi = -1.0;
            std::array<float, 64> vibHistory {};
            int vibWrite = 0;
            int vibCount = 0;
            float vibratoScore = 0.0f;
            int multiVoiceFrames = 0;

            std::atomic<std::uint32_t> linkedKeyPacked { packLinkedSongKey (false, 0, 0, 0x0FFFu) };

            std::array<AtomicTelemetrySlot, 2> telemetrySlots;
            std::atomic<std::uint64_t> telemetrySeq { 0 };

            std::array<AtomicTraceSlot, traceCapacity> traceRing;
            std::atomic<int> traceWrite { 0 };
            std::atomic<int> traceTotal { 0 };
        };
    }

    void vocalRangeBoundsHz (int voiceRangeChoice, int vocalProfileChoice, double& minHz, double& maxHz) noexcept
    {
        switch (vocalProfileChoice)
        {
            case 1:  minHz = 62.0;  maxHz = 360.0;  return;  // Bass
            case 2:  minHz = 78.0;  maxHz = 450.0;  return;  // Baritone
            case 3:  minHz = 98.0;  maxHz = 590.0;  return;  // Tenor
            case 4:  minHz = 146.0; maxHz = 740.0;  return;  // Alto
            case 5:  minHz = 165.0; maxHz = 990.0;  return;  // Mezzo Soprano
            case 6:  minHz = 196.0; maxHz = 1400.0; return;  // Soprano
            case 7:  minHz = 62.0;  maxHz = 1600.0; return;  // Generic
            default: legacyVoiceRangeBounds (voiceRangeChoice, minHz, maxHz); return; // 0 = Legacy
        }
    }

    std::uint16_t scaleMask (int keyRoot, int scaleChoice) noexcept
    {
        const int r = ((keyRoot % 12) + 12) % 12;
        const int s = std::clamp (scaleChoice, 0, 6);
        const std::uint16_t base = baseScaleMasks[static_cast<size_t> (s)];
        std::uint16_t rotated = 0;
        for (int i = 0; i < 12; ++i)
            if ((base & static_cast<std::uint16_t> (1u << i)) != 0)
                rotated |= static_cast<std::uint16_t> (1u << ((i + r) % 12));
        return rotated;
    }

    void applyLinkedSongKey (Effect& fx, bool hasSongKey, int tonic, int modeId, std::uint16_t mask) noexcept
    {
        if (auto* ap = dynamic_cast<MrAutoPitchEffect*> (&fx))
            ap->setLinkedSongKey (hasSongKey, tonic, modeId, mask);
    }

    LinkedSongKey readLinkedSongKey (const Effect& fx) noexcept
    {
        if (const auto* ap = dynamic_cast<const MrAutoPitchEffect*> (&fx))
            return ap->getLinkedSongKey();
        return {};
    }

    bool isKeyOrRefParamId (std::string_view id) noexcept
    {
        if (id == "followSongKey" || id == "key" || id == "scale" || id == "refHz")
            return true;
        if (id.size() >= 5 && id.substr (0, 4) == "note")
            return true;
        return false;
    }

    bool isCharacterPresetParamId (std::string_view id) noexcept
    {
        return id == "retuneMs"
            || id == "strength"
            || id == "tolerance"
            || id == "smooth"
            || id == "voicingGate"
            || id == "sustainRelease"
            || id == "vibratoKeep";
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            ParamSpec { "key",            "Key",             "",   0.0f,  11.0f,   0.0f, false, false, "C|C#|D|D#|E|F|F#|G|G#|A|A#|B" },
            ParamSpec { "scale",          "Scale",           "",   0.0f,   6.0f,   1.0f, false, false, "Chromatic|Major|Minor|Pent Major|Pent Minor|Custom|Harmonic Minor" },
            ParamSpec { "note0",          "Note C",          "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note1",          "Note C#",         "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note2",          "Note D",          "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note3",          "Note D#",         "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note4",          "Note E",          "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note5",          "Note F",          "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note6",          "Note F#",         "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note7",          "Note G",          "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note8",          "Note G#",         "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note9",          "Note A",          "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "note10",         "Note A#",         "",   0.0f,   1.0f,   0.0f, false, true  },
            ParamSpec { "note11",         "Note B",          "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "retuneMs",       "Retune",          "ms", 0.0f, 400.0f,  65.0f, false, false },
            ParamSpec { "strength",       "Amount",          "%",  0.0f,   1.0f,   0.70f, false, false },
            ParamSpec { "tolerance",      "Free Zone",       "ct", 0.0f,  50.0f,  10.0f, false, false },
            ParamSpec { "smooth",         "Slide Prot",      "%",  0.0f,   1.0f,   0.55f, false, false },
            ParamSpec { "voicingGate",    "Voiced Gate",     "%",  0.2f,   0.9f,   0.55f, false, false },
            ParamSpec { "refHz",          "Reference",       "Hz", 430.0f, 450.0f, 440.0f, false, false },
            ParamSpec { "followSongKey",  "Follow Song Key", "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "voiceRange",     "Voice Range",     "",   0.0f,   3.0f,   0.0f, false, false, "Auto|Low|Mid|High" },
            ParamSpec { "sustainRelease", "Sustain Release", "%",  0.0f,   1.0f,   0.45f, false, false },
            ParamSpec { "vibratoKeep",    "Vibrato Keep",    "%",  0.0f,   1.0f,   0.85f, false, false },
            ParamSpec { "outputDb",       "Output Trim",     "dB", -12.0f, 12.0f,  0.0f, false, false },
            ParamSpec { "formantPreserve","Formant Keep",    "",   0.0f,   1.0f,   1.0f, false, true  },
            ParamSpec { "formantShift",   "Formant Shift",   "st", -6.0f,  6.0f,   0.0f, false, false },
            ParamSpec { "vocalProfile",   "Vocal Range",     "",   0.0f,   7.0f,   0.0f, false, false, "Legacy|Bass|Baritone|Tenor|Alto|Mezzo Soprano|Soprano|Generic" }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrAutoPitchEffect>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        const auto* ap = dynamic_cast<const MrAutoPitchEffect*> (&fx);
        return ap != nullptr ? ap->telemetry() : Telemetry {};
    }
}
