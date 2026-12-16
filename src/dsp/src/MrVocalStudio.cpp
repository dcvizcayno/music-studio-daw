#include <ms/dsp/MrVocalStudio.h>
#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/MrAutoPitch.h>
#include <ms/dsp/MrFabPi.h>
#include <ms/dsp/MrSoother.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace ms::dsp::mrVocalStudio
{
    namespace
    {
        constexpr float kPi = static_cast<float> (std::numbers::pi);
        constexpr float kTwoPi = 2.0f * kPi;

        [[nodiscard]] inline float dbToLin (float db) noexcept
        {
            return std::pow (10.0f, db * 0.05f);
        }

        [[nodiscard]] inline float linToDb (float lin) noexcept
        {
            return 20.0f * std::log10 (std::max (lin, 1.0e-6f));
        }

        [[nodiscard]] inline float sanitize (float x) noexcept
        {
            return std::isfinite (x) ? std::clamp (x, -16.0f, 16.0f) : 0.0f;
        }

        [[nodiscard]] std::string toHex (std::string_view in)
        {
            static constexpr char hex[] = "0123456789abcdef";
            std::string out;
            out.reserve (in.size() * 2);
            for (unsigned char c : in)
            {
                out.push_back (hex[(c >> 4) & 0xF]);
                out.push_back (hex[c & 0xF]);
            }
            return out;
        }

        [[nodiscard]] bool fromHex (std::string_view in, std::string& out)
        {
            if ((in.size() & 1u) != 0)
                return false;
            out.clear();
            out.reserve (in.size() / 2);
            auto nibble = [] (char ch) -> int
            {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
                if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
                return -1;
            };
            for (size_t i = 0; i < in.size(); i += 2)
            {
                const int hi = nibble (in[i]);
                const int lo = nibble (in[i + 1]);
                if (hi < 0 || lo < 0)
                    return false;
                out.push_back (static_cast<char> ((hi << 4) | lo));
            }
            return true;
        }

        [[nodiscard]] bool isPrintableAscii (std::string_view s) noexcept
        {
            for (unsigned char c : s)
                if (c < 0x20 || c > 0x7E)
                    return false;
            return true;
        }

        [[nodiscard]] bool isSafeIdToken (std::string_view s) noexcept
        {
            if (s.empty() || s.size() > 64)
                return false;
            for (unsigned char c : s)
                if (! (std::isalnum (c) || c == '_' || c == '-'))
                    return false;
            return true;
        }

        [[nodiscard]] bool isForbiddenTypeName (std::string_view typeId) noexcept
        {
            if (typeId.empty() || typeId.size() > 64)
                return true;
            if (typeId == "mrVocalStudio" || typeId == "mr_vocal_studio" || typeId == "native:mr_vocal_studio")
                return true;
            if (typeId.find ("..") != std::string_view::npos
                || typeId.find ('/') != std::string_view::npos
                || typeId.find ('\\') != std::string_view::npos
                || typeId.find (':') != std::string_view::npos
                || typeId.find (".dll") != std::string_view::npos
                || typeId.find (".vst") != std::string_view::npos
                || typeId.find (".clap") != std::string_view::npos
                || typeId.find (".exe") != std::string_view::npos
                || typeId.find ("plugin") != std::string_view::npos)
                return true;
            return false;
        }

        [[nodiscard]] std::string formatFloat (float v)
        {
            char buf[40];
            std::snprintf (buf, sizeof (buf), "%.6g", static_cast<double> (v));
            return buf;
        }

        [[nodiscard]] bool parseFloat (std::string_view s, float& out)
        {
            if (s.empty() || s.size() > 48)
                return false;
            std::string tmp (s);
            char* end = nullptr;
            const float val = std::strtof (tmp.c_str(), &end);
            if (end != tmp.c_str() + tmp.size() || ! std::isfinite (val))
                return false;
            out = val;
            return true;
        }

        [[nodiscard]] bool parseInt (std::string_view s, int& out)
        {
            if (s.empty() || s.size() > 16)
                return false;
            std::string tmp (s);
            char* end = nullptr;
            const long val = std::strtol (tmp.c_str(), &end, 10);
            if (end != tmp.c_str() + tmp.size())
                return false;
            out = static_cast<int> (val);
            return true;
        }

        [[nodiscard]] std::vector<std::string_view> splitView (std::string_view s, char delim)
        {
            std::vector<std::string_view> parts;
            size_t pos = 0;
            while (pos <= s.size())
            {
                const size_t next = s.find (delim, pos);
                if (next == std::string_view::npos)
                {
                    parts.push_back (s.substr (pos));
                    break;
                }
                parts.push_back (s.substr (pos, next - pos));
                pos = next + 1;
            }
            return parts;
        }

        [[nodiscard]] std::uint16_t scaleMaskForChoice (int root, int scaleIdx) noexcept
        {
            // 0 Chromatic, 1 Major, 2 Minor, 3 Dorian, 4 Phrygian, 5 Lydian, 6 Mixolydian,
            // 7 Harmonic Minor, 8 Melodic Minor, 9 Pent Major, 10 Pent Minor
            static constexpr std::uint16_t baseMasks[11] {
                0x0FFFu, // Chromatic
                0x0AB5u, // Major: 0,2,4,5,7,9,11
                0x05ADu, // Minor: 0,2,3,5,7,8,10
                0x06ADu, // Dorian: 0,2,3,5,7,9,10
                0x05ABu, // Phrygian: 0,1,3,5,7,8,10
                0x0AD5u, // Lydian: 0,2,4,6,7,9,11
                0x06B5u, // Mixolydian: 0,2,4,5,7,9,10
                0x09ADu, // Harmonic Minor: 0,2,3,5,7,8,11
                0x0AADu, // Melodic Minor: 0,2,3,5,7,9,11
                0x0295u, // Pent Major: 0,2,4,7,9
                0x04A9u  // Pent Minor: 0,3,5,7,10
            };
            const int sc = std::clamp (scaleIdx, 0, 10);
            const int r = ((root % 12) + 12) % 12;
            const std::uint16_t m = baseMasks[sc];
            return static_cast<std::uint16_t> (((m << r) | (m >> (12 - r))) & 0x0FFFu);
        }

        [[nodiscard]] int mapScaleToAutoPitchChoice (int manualScale) noexcept
        {
            // mrAutoPitch choices: 0 Chromatic | 1 Major | 2 Minor | 3 Pent Major | 4 Pent Minor | 5 Custom | 6 Harmonic Minor
            switch (manualScale)
            {
                case 0:  return 0;
                case 1:  return 1;
                case 2:  return 2;
                case 7:  return 6;
                case 9:  return 3;
                case 10: return 4;
                default: return 5; // Custom via note0..note11
            }
        }

        // ---- Default label for a child effectType ------------------------------------------------
        [[nodiscard]] std::string defaultLabelFor (std::string_view typeId)
        {
            if (typeId == reverseSwellTypeId)
                return "Reverse Swell";
            if (const auto et = effectTypeFromString (typeId))
                return displayName (*et);
            return std::string (typeId);
        }

        // ---- Built-in Reverse Swell + Tempo-Grid Stutter Stage (100% causal, zero lookahead) -----
        struct CausalReverseSwellStage
        {
            std::vector<float> histL, histR;
            int writePos = 0;
            int maxHist = 1;
            double sr = 48000.0;
            float grainPhase = 0.0f;
            int grainStartOffset = 0;
            int grainLen = 4800;
            float lpL = 0.0f, lpR = 0.0f;
            // Stutter slice state
            int stutterPos = 0;
            int stutterSliceStart = 0;
            int stutterSliceLen = 3000;
            bool stutterLatched = false;

            void prepare (double sampleRate)
            {
                sr = std::max (8000.0, sampleRate);
                maxHist = std::max (4096, static_cast<int> (std::ceil (sr * 2.2)));
                histL.assign (static_cast<size_t> (maxHist), 0.0f);
                histR.assign (static_cast<size_t> (maxHist), 0.0f);
                reset();
            }

            void reset() noexcept
            {
                std::fill (histL.begin(), histL.end(), 0.0f);
                std::fill (histR.begin(), histR.end(), 0.0f);
                writePos = 0;
                grainPhase = 0.0f;
                grainStartOffset = 0;
                lpL = 0.0f;
                lpR = 0.0f;
                stutterPos = 0;
                stutterSliceStart = 0;
                stutterLatched = false;
            }

            void process (float* left, float* right, int numSamples, double bpm,
                          float amount01, float lengthMs, float toneHz, float width01,
                          float repeats01, bool stutterOn, int stutterRateIdx, float stutterMix01) noexcept
            {
                if (histL.empty() || numSamples <= 0)
                    return;

                const int targetGrainLen = std::clamp (static_cast<int> (std::lround (sr * std::clamp (lengthMs, 80.0f, 1200.0f) * 0.001)),
                                                       256, maxHist / 2);
                const float cutoff = std::clamp (toneHz, 300.0f, static_cast<float> (sr * 0.42));
                const float lpAlpha = 1.0f - std::exp (-kTwoPi * cutoff / static_cast<float> (sr));
                const double safeBpm = std::clamp (bpm, 40.0, 240.0);
                static constexpr double divBeats[4] { 1.0, 0.5, 0.25, 0.125 };
                const double beatSec = 60.0 / safeBpm;
                const int targetStutterLen = std::clamp (
                    static_cast<int> (std::lround (beatSec * divBeats[std::clamp (stutterRateIdx, 0, 3)] * sr)),
                    128, maxHist / 2);
                const int xfadeLen = std::max (16, std::min (targetStutterLen / 6, static_cast<int> (sr * 0.004)));

                if (! stutterOn)
                {
                    stutterLatched = false;
                    stutterPos = 0;
                }
                else if (! stutterLatched)
                {
                    stutterLatched = true;
                    stutterSliceLen = targetStutterLen;
                    stutterSliceStart = (writePos - stutterSliceLen + maxHist) % maxHist;
                    stutterPos = 0;
                }

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = left[i];
                    const float inR = right[i];

                    // Always record strictly causal history (current sample written at writePos)
                    histL[static_cast<size_t> (writePos)] = inL;
                    histR[static_cast<size_t> (writePos)] = inR;

                    float outL = inL;
                    float outR = inR;

                    if (amount01 > 1.0e-4f)
                    {
                        if (grainPhase <= 0.0f || grainPhase >= 1.0f)
                        {
                            grainPhase = 0.0f;
                            grainLen = targetGrainLen;
                            // Anchor strictly to past samples: read backwards from writePos - 1
                            grainStartOffset = (writePos - 1 + maxHist) % maxHist;
                        }
                        const int revStep = static_cast<int> (grainPhase * static_cast<float> (grainLen));
                        const int readIdxA = (grainStartOffset - revStep + maxHist * 2) % maxHist;
                        // Secondary overlapping grain offset by half grainLen for smooth swell
                        const float phaseB = grainPhase >= 0.5f ? (grainPhase - 0.5f) : (grainPhase + 0.5f);
                        const int revStepB = static_cast<int> (phaseB * static_cast<float> (grainLen));
                        const int readIdxB = (grainStartOffset - revStepB + maxHist * 2) % maxHist;

                        // Rising swell envelope (Hann with slight forward tilt)
                        const float winA = 0.5f * (1.0f - std::cos (kTwoPi * grainPhase)) * (0.35f + 0.65f * grainPhase);
                        const float winB = 0.5f * (1.0f - std::cos (kTwoPi * phaseB)) * (0.35f + 0.65f * phaseB);

                        float wetL = histL[static_cast<size_t> (readIdxA)] * winA + histL[static_cast<size_t> (readIdxB)] * winB;
                        float wetR = histR[static_cast<size_t> (readIdxA)] * winA + histR[static_cast<size_t> (readIdxB)] * winB;

                        // Gentle stereo width via M/S scaling
                        const float mid = 0.5f * (wetL + wetR);
                        const float side = 0.5f * (wetL - wetR) * (0.5f + 1.2f * width01);
                        wetL = mid + side;
                        wetR = mid - side;

                        // Tone low-pass + bounded feedback
                        lpL += lpAlpha * (wetL - lpL);
                        lpR += lpAlpha * (wetR - lpR);

                        const float fb = std::clamp (repeats01, 0.0f, 0.72f) * 0.45f;
                        histL[static_cast<size_t> (writePos)] = std::clamp (inL + lpL * fb, -4.0f, 4.0f);
                        histR[static_cast<size_t> (writePos)] = std::clamp (inR + lpR * fb, -4.0f, 4.0f);

                        outL += lpL * amount01 * 0.85f;
                        outR += lpR * amount01 * 0.85f;

                        grainPhase += 1.0f / static_cast<float> (std::max (64, grainLen));
                    }

                    if (stutterOn && stutterMix01 > 1.0e-4f && stutterSliceLen > 32)
                    {
                        const int idx = (stutterSliceStart + stutterPos) % maxHist;
                        float sL = histL[static_cast<size_t> (idx)];
                        float sR = histR[static_cast<size_t> (idx)];
                        float env = 1.0f;
                        if (stutterPos < xfadeLen)
                            env = 0.5f * (1.0f - std::cos (kPi * static_cast<float> (stutterPos) / static_cast<float> (xfadeLen)));
                        else if (stutterPos > stutterSliceLen - xfadeLen)
                            env = 0.5f * (1.0f - std::cos (kPi * static_cast<float> (stutterSliceLen - stutterPos) / static_cast<float> (xfadeLen)));
                        outL = outL * (1.0f - stutterMix01) + sL * env * stutterMix01;
                        outR = outR * (1.0f - stutterMix01) + sR * env * stutterMix01;
                        stutterPos = (stutterPos + 1) % stutterSliceLen;
                    }

                    left[i] = sanitize (outL);
                    right[i] = sanitize (outR);
                    writePos = (writePos + 1) % maxHist;
                }
            }
        };

        // ---- VS-12 Causal Low-Latency Tracking Tuner (exact 96 samples @ 48 kHz = 2.0 ms) --------
        struct CausalTrackingTuner
        {
            static constexpr int kBufSize = 2048;
            static constexpr int kDelay = trackingTunerLatencySamples; // 96 samples exact!
            std::array<float, kBufSize> ringL {}, ringR {}, monoHist {};
            int writePos = 0;
            double sr = 48000.0;
            int detectCounter = 0;
            float detectedHz = 0.0f;
            float detectedMidi = -1.0f;
            int targetMidi = -1;
            float confidence = 0.0f;
            bool voiced = false;
            float currentRatio = 1.0f;
            float smoothRatio = 1.0f;
            float phaseA = 0.0f;
            float phaseB = 0.5f;

            void prepare (double sampleRate) noexcept
            {
                sr = std::max (8000.0, sampleRate);
                reset();
            }

            void reset() noexcept
            {
                ringL.fill (0.0f);
                ringR.fill (0.0f);
                monoHist.fill (0.0f);
                writePos = 0;
                detectCounter = 0;
                detectedHz = 0.0f;
                detectedMidi = -1.0f;
                targetMidi = -1;
                confidence = 0.0f;
                voiced = false;
                currentRatio = 1.0f;
                smoothRatio = 1.0f;
                phaseA = 0.0f;
                phaseB = 0.5f;
            }

            [[nodiscard]] static float readFrac (const std::array<float, kBufSize>& buf, float idx) noexcept
            {
                while (idx < 0.0f) idx += static_cast<float> (kBufSize);
                const int i0 = static_cast<int> (idx) % kBufSize;
                const int i1 = (i0 + 1) % kBufSize;
                const float f = idx - std::floor (idx);
                return buf[static_cast<size_t> (i0)] * (1.0f - f) + buf[static_cast<size_t> (i1)] * f;
            }

            void updatePitchEstimate (std::uint16_t scaleMask, int voiceRegister) noexcept
            {
                // Causal autocorrelation on past 512 samples (no future access!)
                constexpr int W = 384;
                int minLag = std::max (24, static_cast<int> (sr / 1100.0));
                int maxLag = std::min (W - 8, static_cast<int> (sr / 75.0));
                if (voiceRegister == 1)      { minLag = std::max (24, static_cast<int> (sr / 440.0));  maxLag = std::min (W - 8, static_cast<int> (sr / 70.0)); }
                else if (voiceRegister == 2) { minLag = std::max (24, static_cast<int> (sr / 700.0));  maxLag = std::min (W - 8, static_cast<int> (sr / 110.0)); }
                else if (voiceRegister == 3) { minLag = std::max (24, static_cast<int> (sr / 1200.0)); maxLag = std::min (W - 8, static_cast<int> (sr / 180.0)); }

                float energy = 0.0f;
                for (int k = 0; k < W; ++k)
                {
                    const int idx = (writePos - 1 - k + kBufSize * 2) % kBufSize;
                    const float s = monoHist[static_cast<size_t> (idx)];
                    energy += s * s;
                }
                if (energy < 1.0e-5f)
                {
                    voiced = false;
                    confidence = 0.0f;
                    detectedHz = 0.0f;
                    detectedMidi = -1.0f;
                    targetMidi = -1;
                    currentRatio = 1.0f;
                    return;
                }

                float bestNorm = 0.0f;
                int bestLag = 0;
                for (int lag = minLag; lag <= maxLag; lag += 2)
                {
                    float num = 0.0f, denA = 0.0f, denB = 0.0f;
                    for (int k = 0; k < W - lag; k += 2)
                    {
                        const float a = monoHist[static_cast<size_t> ((writePos - 1 - k + kBufSize * 2) % kBufSize)];
                        const float b = monoHist[static_cast<size_t> ((writePos - 1 - k - lag + kBufSize * 2) % kBufSize)];
                        num += a * b;
                        denA += a * a;
                        denB += b * b;
                    }
                    const float denom = std::sqrt (std::max (1.0e-12f, denA * denB));
                    const float corr = num / denom;
                    if (corr > bestNorm)
                    {
                        bestNorm = corr;
                        bestLag = lag;
                    }
                }

                if (bestLag > 0 && bestNorm > 0.58f)
                {
                    // Refine around bestLag +/- 1
                    float refinedBest = bestNorm;
                    int refinedLag = bestLag;
                    for (int lag = std::max (minLag, bestLag - 1); lag <= std::min (maxLag, bestLag + 1); ++lag)
                    {
                        float num = 0.0f, denA = 0.0f, denB = 0.0f;
                        for (int k = 0; k < W - lag; ++k)
                        {
                            const float a = monoHist[static_cast<size_t> ((writePos - 1 - k + kBufSize * 2) % kBufSize)];
                            const float b = monoHist[static_cast<size_t> ((writePos - 1 - k - lag + kBufSize * 2) % kBufSize)];
                            num += a * b;
                            denA += a * a;
                            denB += b * b;
                        }
                        const float corr = num / std::sqrt (std::max (1.0e-12f, denA * denB));
                        if (corr > refinedBest)
                        {
                            refinedBest = corr;
                            refinedLag = lag;
                        }
                    }
                    voiced = true;
                    confidence = std::clamp (refinedBest, 0.0f, 1.0f);
                    detectedHz = static_cast<float> (sr / static_cast<double> (refinedLag));
                    detectedMidi = 69.0f + 12.0f * std::log2 (std::max (20.0f, detectedHz) / 440.0f);

                    // Quantize to nearest allowed scale note
                    int bestNote = static_cast<int> (std::lround (detectedMidi));
                    float bestDist = 100.0f;
                    const std::uint16_t mask = (scaleMask == 0) ? 0x0FFFu : scaleMask;
                    for (int delta = -6; delta <= 6; ++delta)
                    {
                        const int cand = static_cast<int> (std::lround (detectedMidi)) + delta;
                        const int pc = ((cand % 12) + 12) % 12;
                        if ((mask & (1u << pc)) != 0)
                        {
                            const float d = std::abs (static_cast<float> (cand) - detectedMidi);
                            if (d < bestDist)
                            {
                                bestDist = d;
                                bestNote = cand;
                            }
                        }
                    }
                    targetMidi = bestNote;
                    const float semitones = std::clamp (static_cast<float> (targetMidi) - detectedMidi, -6.0f, 6.0f);
                    currentRatio = std::pow (2.0f, semitones / 12.0f);
                }
                else
                {
                    voiced = false;
                    confidence = std::clamp (bestNorm, 0.0f, 1.0f);
                    currentRatio = 1.0f;
                }
            }

            void process (float* left, float* right, int numSamples, float strength01,
                          std::uint16_t scaleMask, int voiceRegister) noexcept
            {
                const float str = std::clamp (strength01, 0.0f, 1.0f);
                const float winSamples = static_cast<float> (kDelay); // 96-sample causal OLA window
                const float smoothCoeff = 0.02f;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float inL = left[i];
                    const float inR = right[i];
                    ringL[static_cast<size_t> (writePos)] = inL;
                    ringR[static_cast<size_t> (writePos)] = inR;
                    monoHist[static_cast<size_t> (writePos)] = 0.5f * (inL + inR);

                    if (++detectCounter >= 96)
                    {
                        detectCounter = 0;
                        updatePitchEstimate (scaleMask, voiceRegister);
                    }

                    const float targetRatio = voiced ? (1.0f + (currentRatio - 1.0f) * str) : 1.0f;
                    smoothRatio += smoothCoeff * (targetRatio - smoothRatio);

                    // Exact kDelay delayed dry reference for neutral/zero-strength null
                    const int delayedIdx = (writePos - kDelay + kBufSize * 2) % kBufSize;
                    if (str <= 1.0e-4f || std::abs (smoothRatio - 1.0f) < 1.0e-4f)
                    {
                        left[i] = ringL[static_cast<size_t> (delayedIdx)];
                        right[i] = ringR[static_cast<size_t> (delayedIdx)];
                    }
                    else
                    {
                        // Causal dual-head overlap-add fractional shifter centered around kDelay
                        const float rateDelta = (1.0f - smoothRatio) / winSamples;
                        phaseA += rateDelta;
                        if (phaseA >= 1.0f) phaseA -= 1.0f;
                        if (phaseA < 0.0f)  phaseA += 1.0f;
                        phaseB = phaseA + 0.5f;
                        if (phaseB >= 1.0f) phaseB -= 1.0f;

                        const float delayA = static_cast<float> (kDelay) * 0.5f + phaseA * winSamples;
                        const float delayB = static_cast<float> (kDelay) * 0.5f + phaseB * winSamples;
                        const float wA = 0.5f * (1.0f - std::cos (kTwoPi * phaseA));
                        const float wB = 0.5f * (1.0f - std::cos (kTwoPi * phaseB));
                        const float norm = 1.0f / std::max (0.001f, wA + wB);

                        const float posA = static_cast<float> (writePos) - delayA;
                        const float posB = static_cast<float> (writePos) - delayB;

                        left[i]  = (readFrac (ringL, posA) * wA + readFrac (ringL, posB) * wB) * norm;
                        right[i] = (readFrac (ringR, posA) * wA + readFrac (ringR, posB) * wB) * norm;
                    }

                    writePos = (writePos + 1) % kBufSize;
                }
            }
        };

        // ---- VS-16 Vocal Stabilizer (3-band broad tonal tilt, volume-independent) ----------------
        struct VocalStabilizerStage
        {
            double sr = 48000.0;
            float lpLowL = 0.0f, lpLowR = 0.0f;
            float lpMidL = 0.0f, lpMidR = 0.0f;
            float envLow = 1.0e-4f, envMid = 1.0e-4f, envHigh = 1.0e-4f;
            float lastTiltDb = 0.0f;

            void prepare (double sampleRate) noexcept
            {
                sr = std::max (8000.0, sampleRate);
                reset();
            }

            void reset() noexcept
            {
                lpLowL = lpLowR = lpMidL = lpMidR = 0.0f;
                envLow = envMid = envHigh = 1.0e-4f;
                lastTiltDb = 0.0f;
            }

            void process (float* left, float* right, int numSamples, float strength01, float speedMs) noexcept
            {
                if (strength01 <= 1.0e-4f)
                {
                    lastTiltDb = 0.0f;
                    return;
                }
                const float aLow = 1.0f - std::exp (-kTwoPi * 250.0f / static_cast<float> (sr));
                const float aMid = 1.0f - std::exp (-kTwoPi * 3500.0f / static_cast<float> (sr));
                const float tauSec = std::clamp (speedMs, 10.0f, 500.0f) * 0.001f;
                const float envAlpha = 1.0f - std::exp (-1.0f / (tauSec * static_cast<float> (sr)));
                const float maxCorrDb = 4.5f * std::clamp (strength01, 0.0f, 1.0f);

                for (int i = 0; i < numSamples; ++i)
                {
                    const float xL = left[i], xR = right[i];
                    lpLowL += aLow * (xL - lpLowL);
                    lpLowR += aLow * (xR - lpLowR);
                    lpMidL += aMid * (xL - lpMidL);
                    lpMidR += aMid * (xR - lpMidR);

                    const float lowL = lpLowL, lowR = lpLowR;
                    const float midL = lpMidL - lpLowL, midR = lpMidR - lpLowR;
                    const float hiL  = xL - lpMidL, hiR  = xR - lpMidR;

                    const float eL = 0.5f * (lowL * lowL + lowR * lowR);
                    const float eM = 0.5f * (midL * midL + midR * midR);
                    const float eH = 0.5f * (hiL * hiL + hiR * hiR);

                    envLow  += envAlpha * (eL - envLow);
                    envMid  += envAlpha * (eM - envMid);
                    envHigh += envAlpha * (eH - envHigh);

                    // Only stabilize when voiced mid energy is present
                    float gLow = 1.0f, gHi = 1.0f;
                    if (envMid > 1.0e-6f)
                    {
                        const float lowRatioDb = 10.0f * std::log10 (std::max (envLow, 1.0e-9f) / std::max (envMid, 1.0e-9f));
                        const float hiRatioDb  = 10.0f * std::log10 (std::max (envHigh, 1.0e-9f) / std::max (envMid, 1.0e-9f));
                        // Balanced vocal targets: low ~ -4 dB vs mid, high ~ -8 dB vs mid
                        const float lowErr = std::clamp ((-4.0f - lowRatioDb) * 0.45f, -maxCorrDb, maxCorrDb);
                        const float hiErr  = std::clamp ((-8.0f - hiRatioDb) * 0.45f, -maxCorrDb, maxCorrDb);
                        gLow = dbToLin (lowErr);
                        gHi  = dbToLin (hiErr);
                        lastTiltDb = 0.5f * (hiErr - lowErr);
                    }
                    else
                    {
                        lastTiltDb *= 0.99f;
                    }

                    left[i]  = sanitize (lowL * gLow + midL + hiL * gHi);
                    right[i] = sanitize (lowR * gLow + midR + hiR * gHi);
                }
            }
        };

        // ---- VS-17 Adaptive Breath Control (protects consonants, smooth fades) -------------------
        struct AdaptiveBreathStage
        {
            double sr = 48000.0;
            float lpVoiced = 0.0f;
            float lpHigh = 0.0f;
            float envVoiced = 0.0f;
            float envHigh = 0.0f;
            float envTotal = 0.0f;
            float prevMono = 0.0f;
            float zcrEnv = 0.0f;
            float currentGain = 1.0f;
            float lastReductionDb = 0.0f;

            void prepare (double sampleRate) noexcept
            {
                sr = std::max (8000.0, sampleRate);
                reset();
            }

            void reset() noexcept
            {
                lpVoiced = lpHigh = 0.0f;
                envVoiced = envHigh = envTotal = 0.0f;
                prevMono = 0.0f;
                zcrEnv = 0.0f;
                currentGain = 1.0f;
                lastReductionDb = 0.0f;
            }

            void process (float* left, float* right, int numSamples, float attenDb, float sens01) noexcept
            {
                if (attenDb <= 0.05f)
                {
                    currentGain = 1.0f;
                    lastReductionDb = 0.0f;
                    return;
                }
                const float aVoiced = 1.0f - std::exp (-kTwoPi * 1200.0f / static_cast<float> (sr));
                const float aHigh   = 1.0f - std::exp (-kTwoPi * 3200.0f / static_cast<float> (sr));
                const float envA    = 1.0f - std::exp (-1.0f / (0.015f * static_cast<float> (sr)));
                const float attA    = 1.0f - std::exp (-1.0f / (0.012f * static_cast<float> (sr))); // 12 ms smooth fade in
                const float relA    = 1.0f - std::exp (-1.0f / (0.045f * static_cast<float> (sr))); // 45 ms smooth release

                // Sensitivity tunes the high/voiced ratio threshold and ceiling protection
                const float ratioThresh = 1.45f - 0.95f * std::clamp (sens01, 0.0f, 1.0f); // 1.45 -> 0.50
                const float minGain = dbToLin (-std::clamp (attenDb, 0.0f, 24.0f));

                for (int i = 0; i < numSamples; ++i)
                {
                    const float mono = 0.5f * (left[i] + right[i]);
                    lpVoiced += aVoiced * (mono - lpVoiced);
                    lpHigh   += aHigh * (mono - lpHigh);
                    const float hi = mono - lpHigh;

                    const float zc = ((mono >= 0.0f) != (prevMono >= 0.0f)) ? 1.0f : 0.0f;
                    prevMono = mono;

                    envVoiced += envA * (lpVoiced * lpVoiced - envVoiced);
                    envHigh   += envA * (hi * hi - envHigh);
                    envTotal  += envA * (mono * mono - envTotal);
                    zcrEnv    += envA * (zc - zcrEnv);

                    const float rmsDb = 10.0f * std::log10 (std::max (envTotal, 1.0e-10f));
                    const float hiToVoiced = envHigh / std::max (envVoiced, 1.0e-8f);

                    // Breath signature: unvoiced high-band hiss in moderate pocket (-52..-16 dBFS),
                    // high zero-crossing rate, NOT a loud consonant transient (> -14 dBFS)
                    const bool isBreath = (rmsDb > -52.0f && rmsDb < -15.0f)
                                          && (hiToVoiced > ratioThresh)
                                          && (zcrEnv > (0.12f - 0.05f * sens01));
                    const float targetGain = isBreath ? minGain : 1.0f;
                    const float coeff = (targetGain < currentGain) ? attA : relA;
                    currentGain += coeff * (targetGain - currentGain);

                    left[i]  *= currentGain;
                    right[i] *= currentGain;
                }
                lastReductionDb = linToDb (currentGain);
            }
        };

        // ---- Macro modulation rule table (never silently drives mrSoother Depth!) ----------------
        [[nodiscard]] float computeMacroDeltaFor (std::string_view effectType, std::string_view paramId,
                                                  const std::array<float, paramCount>& outer) noexcept
        {
            const float warmth   = outer[macroWarmthIndex] * 0.01f;
            const float presence = outer[macroPresenceIndex] * 0.01f;
            const float air      = outer[macroAirIndex] * 0.01f;
            const float comp     = outer[macroCompIndex] * 0.01f;
            const float deess    = outer[macroDeEsserIndex] * 0.01f;
            const float drive    = outer[macroDriveIndex] * 0.01f;
            const float tune     = outer[macroTuneIndex] * 0.01f;
            const float width    = outer[macroWidthIndex] * 0.01f;
            const float space    = outer[macroSpaceIndex] * 0.01f;
            const float punch    = outer[macroPunchIndex] * 0.01f;
            const float motion   = outer[macroMotionIndex] * 0.01f;

            // Section 4.1: macros NEVER silently drive mrSoother Depth
            if (effectType == "mrSoother")
                return 0.0f;

            if (effectType == "studioEq")
            {
                if (paramId == "g1") return warmth * 3.5f;
                if (paramId == "g5") return presence * 3.5f;
                if (paramId == "g7") return air * 4.0f;
            }
            else if (effectType == "fetCompressor")
            {
                if (paramId == "input")  return comp * 10.0f + punch * 3.0f;
                if (paramId == "output") return -comp * 3.0f;
            }
            else if (effectType == "optoLeveler")
            {
                if (paramId == "peakReduction") return comp * 35.0f;
            }
            else if (effectType == "compressor")
            {
                if (paramId == "threshold") return -comp * 14.0f;
                if (paramId == "makeup")    return comp * 4.0f;
            }
            else if (effectType == "deEsser")
            {
                if (paramId == "threshold") return -deess * 16.0f;
                if (paramId == "range")     return -deess * 5.0f;
            }
            else if (effectType == "saturator" || effectType == "mrTape" || effectType == "mrBoss")
            {
                if (paramId == "drive")  return drive * 12.0f + warmth * 2.5f;
                if (paramId == "output") return -drive * 3.5f;
            }
            else if (effectType == "mrAutoPitch")
            {
                if (paramId == "strength") return tune * 0.85f;
            }
            else if (effectType == "mrDoubler")
            {
                if (paramId == "mix")   return width * 0.45f;
                if (paramId == "width") return width * 0.40f;
            }
            else if (effectType == "chorus")
            {
                if (paramId == "depth") return motion * 0.55f;
                if (paramId == "mix")   return motion * 0.40f + width * 0.15f;
            }
            else if (effectType == "echoDelay" || effectType == "delay")
            {
                if (paramId == "mix") return space * 0.35f;
            }
            else if (effectType == "spaceReverb" || effectType == "reverb")
            {
                if (paramId == "mix") return space * 0.40f;
            }
            else if (effectType == "transientShaper")
            {
                if (paramId == "attack") return punch * 0.60f;
            }
            return 0.0f;
        }

        // ---- Pre-allocated lock-free runtime graph published to audio thread ---------------------
        struct RuntimeSlot
        {
            ChildNodeSpec spec;
            std::optional<EffectType> builtInType;
            bool isReverseSwell = false;
            bool autoMacroEnable = false;
            std::unique_ptr<Effect> processor;
            // Remembered Mixing-mode settings for mrSoother when Tracking overrides lowLatency
            float savedSootherQuality = 0.0f;
            float savedSootherPhase = 0.0f;
            float savedSootherLowLat = 0.0f;
            bool sootherTrackingApplied = false;
            // Remembered Mixing-mode settings for mrFabPi when Tracking overrides linear phase
            float savedFabPiMode = 1.0f;
            bool fabPiTrackingApplied = false;
            int activeLatency = 0;
        };

        [[nodiscard]] bool slotHasMacroDemand (const RuntimeSlot& slot, const std::array<float, paramCount>& outer) noexcept
        {
            if (! slot.autoMacroEnable || ! slot.spec.macroLinked || slot.spec.locked || slot.spec.opaqueUnknown)
                return false;
            const auto& et = slot.spec.effectType;
            if (et == "mrSoother")
                return false; // Section 4.1: macros NEVER silently engage or drive Mr. Soother
            if (et == "studioEq")
                return outer[macroWarmthIndex] > 0.01f || outer[macroPresenceIndex] > 0.01f || outer[macroAirIndex] > 0.01f;
            if (et == "fetCompressor" || et == "optoLeveler" || et == "compressor")
                return outer[macroCompIndex] > 0.01f || outer[macroPunchIndex] > 0.01f;
            if (et == "deEsser")
                return outer[macroDeEsserIndex] > 0.01f;
            if (et == "saturator" || et == "mrTape" || et == "mrBoss")
                return outer[macroDriveIndex] > 0.01f || outer[macroWarmthIndex] > 0.01f;
            if (et == "mrAutoPitch")
                return outer[macroTuneIndex] > 0.01f;
            if (et == "mrDoubler")
                return outer[macroWidthIndex] > 0.01f;
            if (et == "chorus")
                return outer[macroMotionIndex] > 0.01f;
            if (et == "echoDelay" || et == "delay" || et == "spaceReverb" || et == "reverb")
                return outer[macroSpaceIndex] > 0.01f;
            if (et == reverseSwellTypeId)
                return outer[swellAmountIndex] > 0.01f;
            return false;
        }

        [[nodiscard]] bool isSlotEnabledForOuter (const RuntimeSlot& slot, int idx, int soloIndex,
                                                  const std::array<float, paramCount>& outer) noexcept
        {
            if (soloIndex >= 0)
                return idx == soloIndex;
            if (slot.spec.opaqueUnknown)
                return false;
            if (! slot.spec.bypassed)
                return true;
            return slotHasMacroDemand (slot, outer);
        }

        struct RuntimeGraph
        {
            int count = 0;
            std::array<RuntimeSlot, maxSlots> slots;
            int soloIndex = -1; // -1 = none
            CausalTrackingTuner trackingTuner;
            CausalReverseSwellStage reverseSwell;
            std::vector<float> dryDelayL, dryDelayR;
            std::vector<float> scratchL, scratchR;
            int dryWritePos = 0;
            int maxDryDelay = 1;
            int cachedTotalLatency = 0;
            double sr = 48000.0;
            int maxBlock = 512;

            void prepareBuffers (double sampleRate, int maximumBlockSize)
            {
                sr = std::max (8000.0, sampleRate);
                maxBlock = std::max (64, maximumBlockSize);
                // Up to 262144 samples delay compensation for dry/wet alignment
                maxDryDelay = std::max (8192, static_cast<int> (std::ceil (sr * 2.0)));
                dryDelayL.assign (static_cast<size_t> (maxDryDelay), 0.0f);
                dryDelayR.assign (static_cast<size_t> (maxDryDelay), 0.0f);
                scratchL.assign (static_cast<size_t> (maxBlock), 0.0f);
                scratchR.assign (static_cast<size_t> (maxBlock), 0.0f);
                dryWritePos = 0;
                trackingTuner.prepare (sr);
                reverseSwell.prepare (sr);
            }

            void resetBuffers() noexcept
            {
                std::fill (dryDelayL.begin(), dryDelayL.end(), 0.0f);
                std::fill (dryDelayR.begin(), dryDelayR.end(), 0.0f);
                dryWritePos = 0;
                trackingTuner.reset();
                reverseSwell.reset();
                for (int i = 0; i < count; ++i)
                    if (slots[static_cast<size_t> (i)].processor)
                        slots[static_cast<size_t> (i)].processor->reset();
            }

            [[nodiscard]] int computeTotalLatency (bool trackingMode, const std::array<float, paramCount>& outer,
                                                   std::uint32_t* subMaskOut = nullptr) noexcept
            {
                int total = 0;
                std::uint32_t mask = 0;
                for (int i = 0; i < count; ++i)
                {
                    auto& slot = slots[static_cast<size_t> (i)];
                    const bool enabled = isSlotEnabledForOuter (slot, i, soloIndex, outer);
                    if (! enabled)
                    {
                        slot.activeLatency = 0;
                        continue;
                    }
                    if (slot.isReverseSwell)
                    {
                        if (trackingMode)
                            mask |= subReverseSwellBypassed;
                        slot.activeLatency = 0;
                        continue;
                    }
                    if (! slot.processor || ! slot.builtInType)
                    {
                        slot.activeLatency = 0;
                        continue;
                    }
                    const EffectType et = *slot.builtInType;
                    if (trackingMode)
                    {
                        if (et == EffectType::mrAutoPitch)
                        {
                            mask |= subPitchTrackingPath;
                            slot.activeLatency = trackingTunerLatencySamples;
                            total += slot.activeLatency;
                            continue;
                        }
                        if (et == EffectType::mrSoother)
                        {
                            mask |= subSootherLowLatency;
                            slot.activeLatency = mrSoother::latencyFor (sr, true); // 0 samples
                            total += slot.activeLatency;
                            continue;
                        }
                        if (et == EffectType::mrFabPi)
                        {
                            const int mode = static_cast<int> (std::lround (slot.processor->param (mrFabPi::processingModeIndex)));
                            if (mode == static_cast<int> (mrFabPi::Mode::linearPhase))
                            {
                                mask |= subFabPiZeroLatency;
                                slot.activeLatency = 0;
                                continue;
                            }
                        }
                        if (et == EffectType::limiter)
                        {
                            mask |= subLimiterZeroLatency;
                            slot.activeLatency = 0;
                            continue;
                        }
                        if (et == EffectType::mrDenoise)
                        {
                            mask |= subDenoiseBypassed;
                            slot.activeLatency = 0;
                            continue;
                        }
                    }
                    slot.activeLatency = slot.processor->latencySamples();
                    total += slot.activeLatency;
                }
                if (subMaskOut != nullptr)
                    *subMaskOut = mask;
                cachedTotalLatency = total;
                return total;
            }
        };

        // ---- Main MrVocalStudio Effect Implementation --------------------------------------------
        class MrVocalStudioEffect final : public Effect
        {
        public:
            MrVocalStudioEffect() : Effect (EffectType::mrVocalStudio)
            {
                const auto& sp = specs();
                for (size_t i = 0; i < sp.size(); ++i)
                    params[i].store (sp[i].defaultValue, std::memory_order_relaxed);
                state = defaultRackState();
                rebuildAndPublishGraph();
            }

            ~MrVocalStudioEffect() override
            {
                RuntimeGraph* cur = activeGraph.exchange (nullptr, std::memory_order_acq_rel);
                delete cur;
                for (RuntimeGraph* g : retiredGraphs)
                    delete g;
                retiredGraphs.clear();
            }

            void prepare (double sampleRate, int maximumBlockSize) override
            {
                std::lock_guard<std::mutex> lock (configMutex);
                sr = std::max (8000.0, sampleRate);
                maxBlock = std::max (64, maximumBlockSize);
                stabilizer.prepare (sr);
                breathStage.prepare (sr);
                rebuildAndPublishGraphLocked();
                clearTemporaryMonitorModesLocked();
            }

            void reset() noexcept override
            {
                stabilizer.reset();
                breathStage.reset();
                inRmsStateL = inRmsStateR = outRmsStateL = outRmsStateR = 0.0f;
                inPeakL = inPeakR = outPeakL = outPeakR = 0.0f;
                clipL.store (false, std::memory_order_relaxed);
                clipR.store (false, std::memory_order_relaxed);
                lmInEnergy = lmOutEnergy = 0.0f;
                lmFrozenDb = 0.0f;
                lmFrozen = false;
                soloFade = 1.0f;
                waveWritePos = 0;
                waveInRing.fill (0.0f);
                waveOutRing.fill (0.0f);
                if (auto* g = activeGraph.load (std::memory_order_acquire))
                {
                    g->resetBuffers();
                    for (int i = 0; i < g->count; ++i)
                        if (g->slots[static_cast<size_t> (i)].builtInType == EffectType::mrSoother
                            && g->slots[static_cast<size_t> (i)].processor)
                            mrSoother::setAuditionMode (*g->slots[static_cast<size_t> (i)].processor,
                                                        mrSoother::AuditionMode::normal);
                }
            }

            void setTransportBeat (double beat, bool playing) noexcept override
            {
                transportBeat.store (beat, std::memory_order_relaxed);
                transportPlaying.store (playing, std::memory_order_relaxed);
            }

            [[nodiscard]] int latencySamples() const noexcept override
            {
                const auto* g = activeGraph.load (std::memory_order_acquire);
                if (g == nullptr)
                    return 0;
                std::array<float, paramCount> outer {};
                for (int i = 0; i < paramCount; ++i)
                    outer[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);
                const bool tracking = outer[trackingModeIndex] > 0.5f;
                int total = 0;
                for (int i = 0; i < g->count; ++i)
                {
                    const auto& slot = g->slots[static_cast<size_t> (i)];
                    const bool enabled = isSlotEnabledForOuter (slot, i, g->soloIndex, outer);
                    if (! enabled || slot.isReverseSwell || ! slot.processor || ! slot.builtInType)
                        continue;
                    const EffectType et = *slot.builtInType;
                    if (tracking)
                    {
                        if (et == EffectType::mrAutoPitch) { total += trackingTunerLatencySamples; continue; }
                        if (et == EffectType::mrSoother)   { total += mrSoother::latencyFor (sr, true); continue; }
                        if (et == EffectType::limiter || et == EffectType::mrDenoise) continue;
                        if (et == EffectType::mrFabPi
                            && static_cast<int> (std::lround (slot.processor->param (mrFabPi::processingModeIndex)))
                                   == static_cast<int> (mrFabPi::Mode::linearPhase))
                            continue;
                    }
                    total += slot.processor->latencySamples();
                }
                return total;
            }

            void process (float* left, float* right, int numSamples,
                          const float* sidechainL, const float* sidechainR, double bpm) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                audioInFlight.fetch_add (1, std::memory_order_acquire);
                RuntimeGraph* g = activeGraph.load (std::memory_order_acquire);
                if (g == nullptr)
                {
                    audioInFlight.fetch_sub (1, std::memory_order_release);
                    return;
                }

                // Snapshot all 30 outer params once per block
                std::array<float, paramCount> outer {};
                for (int i = 0; i < paramCount; ++i)
                    outer[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);

                const bool isByp = bypassedFlag.load (std::memory_order_relaxed);
                const bool tracking = outer[trackingModeIndex] > 0.5f;
                const float inTrimDb = std::clamp (outer[inputTrimDbIndex], -24.0f, 24.0f);
                const float outTrimDb = std::clamp (outer[outputTrimDbIndex], -24.0f, 24.0f);
                const float inGain = std::abs (inTrimDb) < 1.0e-4f ? 1.0f : dbToLin (inTrimDb);
                const float outGain = std::abs (outTrimDb) < 1.0e-4f ? 1.0f : dbToLin (outTrimDb);
                const float mix01 = std::clamp (outer[macroMixIndex] * 0.01f, 0.0f, 1.0f);
                const bool ceilOn = outer[ceilingEnabledIndex] > 0.5f;
                const float ceilLin = dbToLin (std::clamp (outer[ceilingDbIndex], -6.0f, 0.0f));
                const bool levelMatchOn = outer[levelMatchAuditionIndex] > 0.5f;

                std::uint32_t subMask = 0;
                const int totalLat = g->computeTotalLatency (tracking, outer, &subMask);

                // Count enabled slots & check if all macros/auxiliary stages are neutral
                int enabledCount = 0;
                for (int i = 0; i < g->count; ++i)
                {
                    const auto& s = g->slots[static_cast<size_t> (i)];
                    if (isSlotEnabledForOuter (s, i, g->soloIndex, outer))
                        ++enabledCount;
                }

                // Process in chunks bounded by g->maxBlock so scratch buffers never overflow
                const double tBeat = transportBeat.load (std::memory_order_relaxed);
                const bool tPlay = transportPlaying.load (std::memory_order_relaxed);
                const float stabStr = std::clamp (outer[stabilizerStrengthIndex] * 0.01f, 0.0f, 1.0f);
                const float stabMs  = std::clamp (outer[stabilizerSpeedIndex], 10.0f, 500.0f);
                const float brAtten = std::clamp (outer[breathAttenDbIndex], 0.0f, 24.0f);
                const float brSens  = std::clamp (outer[breathSensIndex] * 0.01f, 0.0f, 1.0f);
                const float swellOuter = std::clamp (outer[swellAmountIndex] * 0.01f, 0.0f, 1.0f);
                const int stutterRate = std::clamp (static_cast<int> (std::lround (outer[stutterRateIndex])), 0, 3);

                // Resolve effective key/scale mask (Song Info linked or manual)
                const bool followKey = outer[followSongKeyIndex] > 0.5f;
                const bool hasSongKey = linkedHasKey.load (std::memory_order_relaxed);
                const int manRoot = std::clamp (static_cast<int> (std::lround (outer[manualKeyIndex])), 0, 11);
                const int manScale = std::clamp (static_cast<int> (std::lround (outer[manualScaleIndex])), 0, 10);
                const std::uint16_t effMask = (followKey && hasSongKey)
                                                  ? linkedKeyMask.load (std::memory_order_relaxed)
                                                  : scaleMaskForChoice (manRoot, manScale);
                const int voiceReg = std::clamp (static_cast<int> (std::lround (outer[voiceRegisterIndex])), 0, 3);

                // Check pure unity pass-through / Mr. Soother standalone parity fast path
                const bool auxNeutral = (stabStr <= 1.0e-4f) && (brAtten <= 0.05f) && (! ceilOn)
                                        && (! levelMatchOn) && (inGain == 1.0f) && (outGain == 1.0f)
                                        && (mix01 >= 0.9999f);

                // Measure input RMS/Peak & feed dry delay line
                const float vuAlpha = 1.0f - std::exp (-1.0f / (0.300f * static_cast<float> (sr)));
                const float peakDecay = std::exp (-1.0f / (0.400f * static_cast<float> (sr)));

                int offset = 0;
                while (offset < numSamples)
                {
                    const int n = std::min (numSamples - offset, g->maxBlock);
                    float* L = left + offset;
                    float* R = right + offset;
                    const float* scL = sidechainL != nullptr ? (sidechainL + offset) : nullptr;
                    const float* scR = sidechainR != nullptr ? (sidechainR + offset) : nullptr;

                    // Record input metering & push to delay-aligned dry buffer
                    for (int i = 0; i < n; ++i)
                    {
                        const float xL = sanitize (L[i]);
                        const float xR = sanitize (R[i]);
                        inRmsStateL += vuAlpha * (xL * xL - inRmsStateL);
                        inRmsStateR += vuAlpha * (xR * xR - inRmsStateR);
                        inPeakL = std::max (std::abs (xL), inPeakL * peakDecay);
                        inPeakR = std::max (std::abs (xR), inPeakR * peakDecay);
                        lmInEnergy += vuAlpha * (0.5f * (xL * xL + xR * xR) - lmInEnergy);

                        const int dPos = g->dryWritePos;
                        g->dryDelayL[static_cast<size_t> (dPos)] = xL;
                        g->dryDelayR[static_cast<size_t> (dPos)] = xR;
                        const int rPos = (dPos - std::min (totalLat, g->maxDryDelay - 1) + g->maxDryDelay) % g->maxDryDelay;
                        g->scratchL[static_cast<size_t> (i)] = g->dryDelayL[static_cast<size_t> (rPos)];
                        g->scratchR[static_cast<size_t> (i)] = g->dryDelayR[static_cast<size_t> (rPos)];
                        g->dryWritePos = (dPos + 1) % g->maxDryDelay;
                    }

                    // Downsample waveform input ring (1 point per ~256 samples)
                    for (int i = 0; i < n; i += 64)
                    {
                        waveInRing[static_cast<size_t> (waveWritePos)] = 0.5f * (L[i] + R[i]);
                        waveWritePos = (waveWritePos + 1) % waveformPoints;
                    }

                    if (isByp)
                    {
                        // Delay-aligned unity dry bypass (< -100 dBFS null!)
                        std::memcpy (L, g->scratchL.data(), static_cast<size_t> (n) * sizeof (float));
                        std::memcpy (R, g->scratchR.data(), static_cast<size_t> (n) * sizeof (float));
                    }
                    else if (enabledCount == 0 && auxNeutral)
                    {
                        // Bit-exact dry Init (< -120 dBFS null!)
                    }
                    else
                    {
                        if (inGain != 1.0f)
                        {
                            for (int i = 0; i < n; ++i)
                            {
                                L[i] *= inGain;
                                R[i] *= inGain;
                            }
                        }

                        // Pre-rack Breath Control (VS-17)
                        if (brAtten > 0.05f)
                            breathStage.process (L, R, n, brAtten, brSens);

                        // Process enabled internal stages in displayed order
                        for (int sIdx = 0; sIdx < g->count; ++sIdx)
                        {
                            auto& slot = g->slots[static_cast<size_t> (sIdx)];
                            const bool enabled = isSlotEnabledForOuter (slot, sIdx, g->soloIndex, outer);
                            if (! enabled)
                                continue;

                            if (slot.isReverseSwell)
                            {
                                if (! tracking)
                                {
                                    auto getP = [&] (const char* id, float def) -> float
                                    {
                                        const auto it = slot.spec.params.find (id);
                                        return it != slot.spec.params.end() ? it->second : def;
                                    };
                                    const float amt = std::clamp (std::max (getP ("amount", 0.0f) * 0.01f, swellOuter), 0.0f, 1.0f);
                                    const float lenMs = getP ("lengthMs", 360.0f);
                                    const float toneHz = getP ("toneHz", 3800.0f);
                                    const float width = getP ("width", 75.0f) * 0.01f;
                                    const float reps = getP ("repeats", 25.0f) * 0.01f;
                                    const bool stutOn = getP ("stutterEnable", 0.0f) > 0.5f;
                                    const float stutMix = getP ("stutterMix", 85.0f) * 0.01f;
                                    g->reverseSwell.process (L, R, n, bpm, amt, lenMs, toneHz, width, reps,
                                                             stutOn, stutterRate, stutMix);
                                }
                                continue;
                            }

                            if (! slot.processor || ! slot.builtInType)
                                continue;

                            const EffectType et = *slot.builtInType;

                            // Apply Tracking substitutions & restorations cleanly
                            if (et == EffectType::mrSoother)
                            {
                                if (tracking)
                                {
                                    if (! slot.sootherTrackingApplied)
                                    {
                                        slot.savedSootherQuality = slot.processor->param (mrSoother::qualityIndex);
                                        slot.savedSootherPhase   = slot.processor->param (mrSoother::phaseIndex);
                                        slot.savedSootherLowLat  = slot.processor->param (mrSoother::lowLatencyIndex);
                                        slot.sootherTrackingApplied = true;
                                    }
                                    slot.processor->setParam (mrSoother::lowLatencyIndex, 1.0f);
                                }
                                else if (slot.sootherTrackingApplied)
                                {
                                    slot.processor->setParam (mrSoother::qualityIndex, slot.savedSootherQuality);
                                    slot.processor->setParam (mrSoother::phaseIndex, slot.savedSootherPhase);
                                    slot.processor->setParam (mrSoother::lowLatencyIndex, slot.savedSootherLowLat);
                                    slot.sootherTrackingApplied = false;
                                }
                                slot.processor->setTransportBeat (tBeat, tPlay);
                                slot.processor->process (L, R, n, scL, scR, bpm);
                                continue;
                            }

                            if (et == EffectType::mrAutoPitch)
                            {
                                if (tracking)
                                {
                                    float baseStr = slot.processor->param (mrAutoPitch::strengthIndex);
                                    if (slot.spec.macroLinked && ! slot.spec.locked)
                                        baseStr = std::clamp (baseStr + computeMacroDeltaFor ("mrAutoPitch", "strength", outer), 0.0f, 1.0f);
                                    g->trackingTuner.process (L, R, n, baseStr, effMask, voiceReg);
                                    continue;
                                }
                                // Push Song Info key + manual key/scale + macroTune to mrAutoPitch
                                slot.processor->setParam (mrAutoPitch::followSongKeyIndex, followKey ? 1.0f : 0.0f);
                                slot.processor->setParam (mrAutoPitch::keyIndex, static_cast<float> (manRoot));
                                slot.processor->setParam (mrAutoPitch::scaleIndex, static_cast<float> (mapScaleToAutoPitchChoice (manScale)));
                                slot.processor->setParam (mrAutoPitch::voiceRangeIndex, static_cast<float> (voiceReg));
                                for (int pc = 0; pc < 12; ++pc)
                                    slot.processor->setParam (mrAutoPitch::noteBaseIndex + pc, ((effMask & (1u << pc)) != 0) ? 1.0f : 0.0f);
                                if (followKey && hasSongKey)
                                    mrAutoPitch::applyLinkedSongKey (*slot.processor, true,
                                                                     linkedTonic.load (std::memory_order_relaxed),
                                                                     linkedModeId.load (std::memory_order_relaxed),
                                                                     effMask);
                                else
                                    mrAutoPitch::applyLinkedSongKey (*slot.processor, false, 0, 0, 0x0FFFu);
                            }

                            if (et == EffectType::mrFabPi)
                            {
                                if (tracking)
                                {
                                    const int mode = static_cast<int> (std::lround (slot.processor->param (mrFabPi::processingModeIndex)));
                                    if (mode == static_cast<int> (mrFabPi::Mode::linearPhase))
                                    {
                                        if (! slot.fabPiTrackingApplied)
                                        {
                                            slot.savedFabPiMode = static_cast<float> (mode);
                                            slot.fabPiTrackingApplied = true;
                                        }
                                        slot.processor->setParam (mrFabPi::processingModeIndex, 0.0f);
                                    }
                                }
                                else if (slot.fabPiTrackingApplied)
                                {
                                    slot.processor->setParam (mrFabPi::processingModeIndex, slot.savedFabPiMode);
                                    slot.fabPiTrackingApplied = false;
                                }
                            }

                            if (tracking && et == EffectType::limiter)
                            {
                                // Zero-latency soft ceiling substitute in Tracking mode
                                const float limCeil = dbToLin (std::clamp (slot.processor->param (0), -12.0f, 0.0f));
                                for (int i = 0; i < n; ++i)
                                {
                                    L[i] = std::clamp (L[i], -limCeil, limCeil);
                                    R[i] = std::clamp (R[i], -limCeil, limCeil);
                                }
                                continue;
                            }

                            if (tracking && et == EffectType::mrDenoise)
                                continue;

                            // Apply macro modulation to linked, unlocked children (without mutating stored base)
                            if (slot.spec.macroLinked && ! slot.spec.locked)
                                applyMacrosToSlot (slot, outer);

                            slot.processor->setTransportBeat (tBeat, tPlay);
                            slot.processor->process (L, R, n, scL, scR, bpm);
                        }

                        // Post-rack Vocal Stabilizer (VS-16)
                        if (stabStr > 1.0e-4f)
                            stabilizer.process (L, R, n, stabStr, stabMs);

                        // Output trim
                        if (outGain != 1.0f)
                        {
                            for (int i = 0; i < n; ++i)
                            {
                                L[i] *= outGain;
                                R[i] *= outGain;
                            }
                        }

                        // Latency-aligned wet/dry blend (macroMix)
                        if (mix01 < 0.9999f)
                        {
                            const float dryG = 1.0f - mix01;
                            for (int i = 0; i < n; ++i)
                            {
                                L[i] = g->scratchL[static_cast<size_t> (i)] * dryG + L[i] * mix01;
                                R[i] = g->scratchR[static_cast<size_t> (i)] * dryG + R[i] * mix01;
                            }
                        }

                        // Level-Match Audition (bounded +/-6 dB, refuses silence, freezes trim when active)
                        if (levelMatchOn)
                        {
                            float blockOutE = 0.0f;
                            for (int i = 0; i < n; ++i)
                                blockOutE += 0.5f * (L[i] * L[i] + R[i] * R[i]);
                            lmOutEnergy += vuAlpha * ((blockOutE / static_cast<float> (n)) - lmOutEnergy);

                            const float inDb = 10.0f * std::log10 (std::max (lmInEnergy, 1.0e-10f));
                            const float outDb = 10.0f * std::log10 (std::max (lmOutEnergy, 1.0e-10f));
                            if (inDb < -55.0f || outDb < -55.0f)
                            {
                                lmRefusedSilence = true;
                                lmFrozenDb = 0.0f;
                            }
                            else
                            {
                                lmRefusedSilence = false;
                                if (! lmFrozen)
                                {
                                    lmFrozenDb = std::clamp (inDb - outDb, -6.0f, 6.0f);
                                    lmFrozen = true;
                                }
                                const float lmGain = dbToLin (lmFrozenDb);
                                for (int i = 0; i < n; ++i)
                                {
                                    L[i] *= lmGain;
                                    R[i] *= lmGain;
                                }
                            }
                        }
                        else
                        {
                            lmFrozen = false;
                            lmFrozenDb = 0.0f;
                            lmRefusedSilence = false;
                        }

                        // Post-blend safety ceiling (when enabled)
                        if (ceilOn)
                        {
                            for (int i = 0; i < n; ++i)
                            {
                                const float aL = std::abs (L[i]);
                                const float aR = std::abs (R[i]);
                                const float pk = std::max (aL, aR);
                                if (pk > ceilLin)
                                {
                                    const float scale = ceilLin / pk;
                                    L[i] *= scale;
                                    R[i] *= scale;
                                }
                            }
                        }
                    }

                    // Measure post-output VU / Peak / Clip & output waveform ring
                    for (int i = 0; i < n; ++i)
                    {
                        const float yL = sanitize (L[i]);
                        const float yR = sanitize (R[i]);
                        L[i] = yL;
                        R[i] = yR;
                        outRmsStateL += vuAlpha * (yL * yL - outRmsStateL);
                        outRmsStateR += vuAlpha * (yR * yR - outRmsStateR);
                        outPeakL = std::max (std::abs (yL), outPeakL * peakDecay);
                        outPeakR = std::max (std::abs (yR), outPeakR * peakDecay);
                        if (std::abs (yL) >= 0.9999f) clipL.store (true, std::memory_order_relaxed);
                        if (std::abs (yR) >= 0.9999f) clipR.store (true, std::memory_order_relaxed);
                    }
                    int outWavePos = (waveWritePos - (n + 63) / 64 + waveformPoints * 4) % waveformPoints;
                    for (int i = 0; i < n; i += 64)
                    {
                        waveOutRing[static_cast<size_t> (outWavePos)] = 0.5f * (L[i] + R[i]);
                        outWavePos = (outWavePos + 1) % waveformPoints;
                    }

                    offset += n;
                }

                // Publish lock-free telemetry snapshot into inactive buffer then flip index
                const int nextTel = 1 - telemetryIndex.load (std::memory_order_relaxed);
                Telemetry& t = telemetryBuf[static_cast<size_t> (nextTel)];
                for (int i = 0; i < waveformPoints; ++i)
                {
                    const int idx = (waveWritePos + i) % waveformPoints;
                    t.inputWave[static_cast<size_t> (i)] = waveInRing[static_cast<size_t> (idx)];
                    t.outputWave[static_cast<size_t> (i)] = waveOutRing[static_cast<size_t> (idx)];
                }
                t.inputVuDbL = linToDb (std::sqrt (std::max (inRmsStateL, 1.0e-12f)));
                t.inputVuDbR = linToDb (std::sqrt (std::max (inRmsStateR, 1.0e-12f)));
                t.outputVuDbL = linToDb (std::sqrt (std::max (outRmsStateL, 1.0e-12f)));
                t.outputVuDbR = linToDb (std::sqrt (std::max (outRmsStateR, 1.0e-12f)));
                t.inputPeakDbL = linToDb (inPeakL);
                t.inputPeakDbR = linToDb (inPeakR);
                t.outputPeakDbL = linToDb (outPeakL);
                t.outputPeakDbR = linToDb (outPeakR);
                t.clipL = clipL.load (std::memory_order_relaxed);
                t.clipR = clipR.load (std::memory_order_relaxed);
                t.childCount = g->count;
                t.totalLatencySamples = totalLat;
                t.totalLatencyMs = static_cast<float> (totalLat * 1000.0 / sr);
                t.trackingActive = tracking;
                t.trackingSubstitutionsMask = subMask;
                t.levelMatchOffsetDb = lmFrozenDb;
                t.levelMatchRefusedSilence = lmRefusedSilence;
                t.stabilizerTiltDb = stabilizer.lastTiltDb;
                t.breathReductionDb = breathStage.lastReductionDb;
                t.bypassed = isByp;
                t.sootherKeyStatus = mrSoother::KeyStatus::internal;
                t.sootherDeepestCutDb = 0.0f;
                t.voiced = false;
                t.detectedPitchHz = 0.0f;
                t.detectedMidi = -1.0f;
                t.targetMidi = -1;
                t.pitchConfidence = 0.0f;

                float worstGr = 0.0f;
                for (int i = 0; i < g->count; ++i)
                {
                    const auto& slot = g->slots[static_cast<size_t> (i)];
                    auto& ct = t.children[static_cast<size_t> (i)];
                    const bool enabled = isSlotEnabledForOuter (slot, i, g->soloIndex, outer);
                    ct.active = enabled;
                    ct.bypassed = slot.spec.bypassed;
                    ct.soloed = (g->soloIndex == i);
                    ct.latencySamples = slot.activeLatency;
                    ct.latencyMs = static_cast<float> (slot.activeLatency * 1000.0 / sr);
                    ct.gainReductionDb = 0.0f;

                    if (slot.processor && slot.builtInType)
                    {
                        ct.gainReductionDb = slot.processor->gainReductionDb();
                        worstGr = std::min (worstGr, ct.gainReductionDb);

                        if (*slot.builtInType == EffectType::mrSoother)
                        {
                            const auto st = mrSoother::readTelemetry (*slot.processor);
                            t.sootherKeyStatus = st.keyStatus;
                            t.sootherDeepestCutDb = st.deepestCutDb;
                            if (st.deepestCutDb > 0.0f)
                                ct.gainReductionDb = -st.deepestCutDb;
                        }
                        else if (*slot.builtInType == EffectType::mrAutoPitch)
                        {
                            if (tracking && enabled)
                            {
                                t.voiced = g->trackingTuner.voiced;
                                t.detectedPitchHz = g->trackingTuner.detectedHz;
                                t.detectedMidi = g->trackingTuner.detectedMidi;
                                t.targetMidi = g->trackingTuner.targetMidi;
                                t.pitchConfidence = g->trackingTuner.confidence;
                            }
                            else
                            {
                                const auto pt = mrAutoPitch::readTelemetry (*slot.processor);
                                t.voiced = pt.voiced;
                                t.detectedMidi = pt.detectedMidi;
                                t.targetMidi = pt.targetMidi;
                                t.pitchConfidence = pt.confidence;
                                t.detectedPitchHz = pt.detectedMidi > 0.0f
                                                        ? (440.0f * std::pow (2.0f, (pt.detectedMidi - 69.0f) / 12.0f))
                                                        : 0.0f;
                            }
                        }
                    }
                }
                reduction.store (worstGr, std::memory_order_relaxed);
                telemetryIndex.store (nextTel, std::memory_order_release);

                audioInFlight.fetch_sub (1, std::memory_order_release);
            }

            [[nodiscard]] std::string saveState() const override
            {
                std::lock_guard<std::mutex> lock (configMutex);
                RackState copy = state;
                // Sync nested child states (e.g. mrSoother UI/lock state, mrFabPi ref spectrum)
                if (const auto* g = activeGraph.load (std::memory_order_acquire))
                {
                    for (int i = 0; i < g->count && i < static_cast<int> (copy.children.size()); ++i)
                        if (g->slots[static_cast<size_t> (i)].processor)
                            copy.children[static_cast<size_t> (i)].childState = g->slots[static_cast<size_t> (i)].processor->saveState();
                }
                return encodeState (copy);
            }

            void loadState (std::string_view text) override
            {
                RackState decoded;
                if (! decodeState (text, decoded, nullptr))
                    return; // Atomic reject: preserve current state untouched
                std::lock_guard<std::mutex> lock (configMutex);
                state = std::move (decoded);
                soloId.clear(); // Temporary solo never persists across loadState
                rebuildAndPublishGraphLocked();
                clearTemporaryMonitorModesLocked();
            }

            // ---- Public control helpers called via ms::dsp::mrVocalStudio namespace --------------
            [[nodiscard]] Telemetry readTel() const noexcept
            {
                const int idx = telemetryIndex.load (std::memory_order_acquire);
                return telemetryBuf[static_cast<size_t> (idx)];
            }

            [[nodiscard]] RackState readState() const
            {
                std::lock_guard<std::mutex> lock (configMutex);
                RackState copy = state;
                if (const auto* g = activeGraph.load (std::memory_order_acquire))
                {
                    for (int i = 0; i < g->count && i < static_cast<int> (copy.children.size()); ++i)
                        if (g->slots[static_cast<size_t> (i)].processor)
                            copy.children[static_cast<size_t> (i)].childState = g->slots[static_cast<size_t> (i)].processor->saveState();
                }
                return copy;
            }

            bool applyState (const RackState& next, std::string* err)
            {
                if (next.schemaVersion != 1)
                {
                    if (err) *err = "Unsupported rack schema version.";
                    return false;
                }
                if (next.children.size() > static_cast<size_t> (maxSlots))
                {
                    if (err) *err = "Rack capacity limit (16 slots) exceeded.";
                    return false;
                }
                std::set<std::string> seenIds;
                for (const auto& c : next.children)
                {
                    if (! isSafeIdToken (c.childId) || ! seenIds.insert (c.childId).second)
                    {
                        if (err) *err = "Duplicate or invalid child ID.";
                        return false;
                    }
                    if (! c.opaqueUnknown && ! isAllowedChildType (c.effectType))
                    {
                        if (err) *err = "Disallowed or recursive child effect type.";
                        return false;
                    }
                    for (const auto& [k, v] : c.params)
                        if (! std::isfinite (v))
                        {
                            if (err) *err = "Non-finite child parameter value.";
                            return false;
                        }
                }
                std::lock_guard<std::mutex> lock (configMutex);
                state = next;
                rebuildAndPublishGraphLocked();
                return true;
            }

            std::string insertChildStage (std::string_view typeId, int insertIndex, std::string* err)
            {
                if (! isAllowedChildType (typeId))
                {
                    if (err) *err = "Effect type is not allowed inside Mr. Vocal Studio.";
                    return {};
                }
                std::lock_guard<std::mutex> lock (configMutex);
                if (static_cast<int> (state.children.size()) >= maxSlots)
                {
                    if (err) *err = "Rack is full (maximum 16 stages).";
                    return {};
                }
                ChildNodeSpec node;
                node.childId = generateUniqueChildIdLocked (typeId);
                node.effectType = std::string (typeId);
                node.label = defaultLabelFor (typeId);
                node.bypassed = (typeId == "mrSoother");
                node.macroLinked = (typeId != "mrSoother");
                if (const auto et = effectTypeFromString (typeId))
                {
                    for (const auto& sp : paramSpecs (*et))
                        node.params[sp.id] = sp.defaultValue;
                }
                const int idx = (insertIndex < 0 || insertIndex > static_cast<int> (state.children.size()))
                                    ? static_cast<int> (state.children.size())
                                    : insertIndex;
                state.children.insert (state.children.begin() + idx, node);
                rebuildAndPublishGraphLocked();
                return node.childId;
            }

            bool removeChildStage (std::string_view childId)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                const auto it = std::find_if (state.children.begin(), state.children.end(),
                                              [&] (const auto& c) { return c.childId == childId; });
                if (it == state.children.end())
                    return false;
                if (soloId == childId)
                    soloId.clear();
                state.children.erase (it);
                rebuildAndPublishGraphLocked();
                return true;
            }

            bool moveChildStage (std::string_view childId, int newIndex)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                const int n = static_cast<int> (state.children.size());
                int oldIdx = -1;
                for (int i = 0; i < n; ++i)
                    if (state.children[static_cast<size_t> (i)].childId == childId)
                        oldIdx = i;
                if (oldIdx < 0)
                    return false;
                const int clamped = std::clamp (newIndex, 0, n - 1);
                if (oldIdx == clamped)
                    return true;
                ChildNodeSpec item = std::move (state.children[static_cast<size_t> (oldIdx)]);
                state.children.erase (state.children.begin() + oldIdx);
                state.children.insert (state.children.begin() + clamped, std::move (item));
                rebuildAndPublishGraphLocked();
                return true;
            }

            std::string duplicateChildStage (std::string_view childId, std::string* err)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                if (static_cast<int> (state.children.size()) >= maxSlots)
                {
                    if (err) *err = "Rack is full (maximum 16 stages).";
                    return {};
                }
                int idx = -1;
                for (int i = 0; i < static_cast<int> (state.children.size()); ++i)
                    if (state.children[static_cast<size_t> (i)].childId == childId)
                        idx = i;
                if (idx < 0)
                {
                    if (err) *err = "Child stage not found.";
                    return {};
                }
                ChildNodeSpec copy = state.children[static_cast<size_t> (idx)];
                copy.childId = generateUniqueChildIdLocked (copy.effectType);
                state.children.insert (state.children.begin() + idx + 1, copy);
                rebuildAndPublishGraphLocked();
                return copy.childId;
            }

            bool replaceChildStage (std::string_view childId, std::string_view newTypeId, std::string* err)
            {
                if (! isAllowedChildType (newTypeId))
                {
                    if (err) *err = "Effect type is not allowed inside Mr. Vocal Studio.";
                    return false;
                }
                std::lock_guard<std::mutex> lock (configMutex);
                for (auto& c : state.children)
                {
                    if (c.childId == childId)
                    {
                        c.effectType = std::string (newTypeId);
                        c.label = defaultLabelFor (newTypeId);
                        c.opaqueUnknown = false;
                        c.params.clear();
                        c.macroOffsets.clear();
                        c.childState.clear();
                        if (const auto et = effectTypeFromString (newTypeId))
                            for (const auto& sp : paramSpecs (*et))
                                c.params[sp.id] = sp.defaultValue;
                        rebuildAndPublishGraphLocked();
                        return true;
                    }
                }
                if (err) *err = "Child stage not found.";
                return false;
            }

            bool setChildBypassed (std::string_view childId, bool byp)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                for (size_t i = 0; i < state.children.size(); ++i)
                {
                    if (state.children[i].childId == childId)
                    {
                        state.children[i].bypassed = byp;
                        if (auto* g = activeGraph.load (std::memory_order_acquire))
                            if (static_cast<int> (i) < g->count)
                            {
                                g->slots[i].spec.bypassed = byp;
                                g->slots[i].autoMacroEnable = false;
                            }
                        return true;
                    }
                }
                return false;
            }

            bool setChildLock (std::string_view childId, bool locked)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                for (size_t i = 0; i < state.children.size(); ++i)
                {
                    if (state.children[i].childId == childId)
                    {
                        state.children[i].locked = locked;
                        if (auto* g = activeGraph.load (std::memory_order_acquire))
                            if (static_cast<int> (i) < g->count)
                                g->slots[i].spec.locked = locked;
                        return true;
                    }
                }
                return false;
            }

            bool setChildParameter (std::string_view childId, std::string_view paramId, float value)
            {
                if (! std::isfinite (value))
                    return false;
                std::lock_guard<std::mutex> lock (configMutex);
                for (size_t i = 0; i < state.children.size(); ++i)
                {
                    auto& c = state.children[i];
                    if (c.childId != childId)
                        continue;
                    float clamped = value;
                    int pIdx = -1;
                    if (const auto et = effectTypeFromString (c.effectType))
                    {
                        pIdx = paramIndex (*et, paramId);
                        if (pIdx < 0)
                            return false;
                        const auto& sp = paramSpecs (*et)[static_cast<size_t> (pIdx)];
                        clamped = std::clamp (value, sp.min, sp.max);
                    }
                    c.params[std::string (paramId)] = clamped;
                    if (auto* g = activeGraph.load (std::memory_order_acquire))
                    {
                        if (static_cast<int> (i) < g->count)
                        {
                            g->slots[i].spec.params[std::string (paramId)] = clamped;
                            if (pIdx >= 0 && g->slots[i].processor)
                                g->slots[i].processor->setParam (pIdx, clamped);
                        }
                    }
                    return true;
                }
                return false;
            }

            std::optional<float> getChildParameter (std::string_view childId, std::string_view paramId) const
            {
                std::lock_guard<std::mutex> lock (configMutex);
                for (const auto& c : state.children)
                {
                    if (c.childId != childId)
                        continue;
                    const auto it = c.params.find (std::string (paramId));
                    if (it != c.params.end())
                        return it->second;
                    if (const auto et = effectTypeFromString (c.effectType))
                    {
                        const int idx = paramIndex (*et, paramId);
                        if (idx >= 0)
                            return paramSpecs (*et)[static_cast<size_t> (idx)].defaultValue;
                    }
                }
                return std::nullopt;
            }

            bool setChildStateBlob (std::string_view childId, std::string_view blob)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                for (size_t i = 0; i < state.children.size(); ++i)
                {
                    if (state.children[i].childId == childId)
                    {
                        state.children[i].childState = std::string (blob);
                        if (auto* g = activeGraph.load (std::memory_order_acquire))
                            if (static_cast<int> (i) < g->count && g->slots[i].processor)
                                g->slots[i].processor->loadState (blob);
                        return true;
                    }
                }
                return false;
            }

            std::string getChildStateBlob (std::string_view childId) const
            {
                std::lock_guard<std::mutex> lock (configMutex);
                for (size_t i = 0; i < state.children.size(); ++i)
                {
                    if (state.children[i].childId == childId)
                    {
                        if (const auto* g = activeGraph.load (std::memory_order_acquire))
                            if (static_cast<int> (i) < g->count && g->slots[i].processor)
                                return g->slots[i].processor->saveState();
                        return state.children[i].childState;
                    }
                }
                return {};
            }

            // VS-11 jump-free Link / Unlink
            bool setChildLinked (std::string_view childId, bool linked)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                std::array<float, paramCount> outer {};
                for (int i = 0; i < paramCount; ++i)
                    outer[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);

                for (size_t i = 0; i < state.children.size(); ++i)
                {
                    auto& c = state.children[i];
                    if (c.childId != childId)
                        continue;
                    if (c.macroLinked == linked)
                        return true;

                    if (const auto et = effectTypeFromString (c.effectType))
                    {
                        const auto& sps = paramSpecs (*et);
                        if (! linked)
                        {
                            // Unlink: freeze exact audible value into c.params, clear macroOffsets
                            for (const auto& sp : sps)
                            {
                                const float base = c.params.count (sp.id) ? c.params[sp.id] : sp.defaultValue;
                                const float off = c.macroOffsets.count (sp.id) ? c.macroOffsets[sp.id] : 0.0f;
                                const float delta = computeMacroDeltaFor (c.effectType, sp.id, outer);
                                const float audible = std::clamp (base + delta + off, sp.min, sp.max);
                                c.params[sp.id] = audible;
                            }
                            c.macroOffsets.clear();
                            c.macroLinked = false;
                        }
                        else
                        {
                            // Relink: calculate offset = currentAudible - (base + macroDelta) for jump-free handoff
                            c.macroOffsets.clear();
                            for (const auto& sp : sps)
                            {
                                const float currentAudible = c.params.count (sp.id) ? c.params[sp.id] : sp.defaultValue;
                                const float delta = computeMacroDeltaFor (c.effectType, sp.id, outer);
                                if (std::abs (delta) > 1.0e-5f)
                                    c.macroOffsets[sp.id] = -delta;
                            }
                            c.macroLinked = true;
                        }
                    }
                    else
                    {
                        c.macroLinked = linked;
                    }
                    rebuildAndPublishGraphLocked();
                    return true;
                }
                return false;
            }

            float computeEffectiveChildParam (std::string_view childId, std::string_view paramId) const
            {
                std::lock_guard<std::mutex> lock (configMutex);
                std::array<float, paramCount> outer {};
                for (int i = 0; i < paramCount; ++i)
                    outer[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);

                for (const auto& c : state.children)
                {
                    if (c.childId != childId)
                        continue;
                    float base = 0.0f;
                    float lo = -1.0e9f, hi = 1.0e9f;
                    if (const auto et = effectTypeFromString (c.effectType))
                    {
                        const int idx = paramIndex (*et, paramId);
                        if (idx >= 0)
                        {
                            const auto& sp = paramSpecs (*et)[static_cast<size_t> (idx)];
                            base = sp.defaultValue;
                            lo = sp.min;
                            hi = sp.max;
                        }
                    }
                    if (const auto it = c.params.find (std::string (paramId)); it != c.params.end())
                        base = it->second;
                    if (! c.macroLinked || c.locked)
                        return std::clamp (base, lo, hi);
                    const float delta = computeMacroDeltaFor (c.effectType, paramId, outer);
                    const float off = c.macroOffsets.count (std::string (paramId)) ? c.macroOffsets.at (std::string (paramId)) : 0.0f;
                    return std::clamp (base + delta + off, lo, hi);
                }
                return 0.0f;
            }

            bool applyChildPresetById (std::string_view childId, std::string_view presetId)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                for (size_t i = 0; i < state.children.size(); ++i)
                {
                    auto& c = state.children[i];
                    if (c.childId != childId)
                        continue;
                    if (c.locked)
                        return false;
                    const auto et = effectTypeFromString (c.effectType);
                    if (! et)
                        return false;
                    const auto& bank = builtInPresets (*et);
                    const auto it = std::find_if (bank.begin(), bank.end(),
                                                  [&] (const auto& p) { return p.id == presetId; });
                    if (it == bank.end())
                        return false;
                    // Load sparse preset from native defaults to avoid stale bands (Section 4.1)
                    c.params.clear();
                    for (const auto& sp : paramSpecs (*et))
                        c.params[sp.id] = sp.defaultValue;
                    for (const auto& [k, v] : it->params)
                    {
                        const int pIdx = paramIndex (*et, k);
                        if (pIdx >= 0)
                        {
                            const auto& sp = paramSpecs (*et)[static_cast<size_t> (pIdx)];
                            c.params[k] = std::clamp (v, sp.min, sp.max);
                        }
                    }
                    // Preserve parent preset, unrelated modules, key, tempo, locks, and bypass!
                    rebuildAndPublishGraphLocked();
                    return true;
                }
                return false;
            }

            void setSolo (std::string_view childId)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                soloId = std::string (childId);
                int idx = -1;
                if (! soloId.empty())
                {
                    for (int i = 0; i < static_cast<int> (state.children.size()); ++i)
                        if (state.children[static_cast<size_t> (i)].childId == soloId)
                            idx = i;
                }
                if (auto* g = activeGraph.load (std::memory_order_acquire))
                    g->soloIndex = idx;
            }

            std::string getSolo() const
            {
                std::lock_guard<std::mutex> lock (configMutex);
                return soloId;
            }

            void setSootherAud (std::string_view childId, mrSoother::AuditionMode mode, int band)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                if (auto* g = activeGraph.load (std::memory_order_acquire))
                {
                    for (int i = 0; i < g->count; ++i)
                    {
                        auto& slot = g->slots[static_cast<size_t> (i)];
                        if (slot.spec.childId == childId && slot.builtInType == EffectType::mrSoother && slot.processor)
                        {
                            mrSoother::setListenBand (*slot.processor, band);
                            mrSoother::setAuditionMode (*slot.processor, mode);
                            return;
                        }
                    }
                }
            }

            void clearMonitors() noexcept
            {
                if (auto* g = activeGraph.load (std::memory_order_acquire))
                {
                    g->soloIndex = -1;
                    for (int i = 0; i < g->count; ++i)
                        if (g->slots[static_cast<size_t> (i)].builtInType == EffectType::mrSoother
                            && g->slots[static_cast<size_t> (i)].processor)
                            mrSoother::setAuditionMode (*g->slots[static_cast<size_t> (i)].processor,
                                                        mrSoother::AuditionMode::normal);
                }
            }

            void setBypassFlag (bool b) noexcept
            {
                bypassedFlag.store (b, std::memory_order_relaxed);
                if (b)
                    clearMonitors();
            }

            bool getBypassFlag() const noexcept { return bypassedFlag.load (std::memory_order_relaxed); }

            void resetClips() noexcept
            {
                clipL.store (false, std::memory_order_relaxed);
                clipR.store (false, std::memory_order_relaxed);
                inPeakL = inPeakR = outPeakL = outPeakR = 0.0f;
            }

            void setLinkedKey (bool hasKey, int tonic, int modeId, std::uint16_t mask) noexcept
            {
                linkedHasKey.store (hasKey, std::memory_order_relaxed);
                linkedTonic.store (std::clamp (tonic, 0, 11), std::memory_order_relaxed);
                linkedModeId.store (modeId, std::memory_order_relaxed);
                linkedKeyMask.store (mask == 0 ? 0x0FFFu : (mask & 0x0FFFu), std::memory_order_relaxed);
            }

            void captureSlot (int slot)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                RackSnapshot snap;
                for (int i = 0; i < paramCount; ++i)
                    snap.outerParams[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);
                snap.children = state.children;
                snap.valid = true;
                if (slot == 0) state.slotA = std::move (snap);
                else           state.slotB = std::move (snap);
            }

            void switchSlot (int slot)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                const int target = slot == 1 ? 1 : 0;
                if (state.activeAbSlot == target)
                    return;
                // Save current slot first
                RackSnapshot cur;
                for (int i = 0; i < paramCount; ++i)
                    cur.outerParams[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);
                cur.children = state.children;
                cur.valid = true;
                if (state.activeAbSlot == 0) state.slotA = std::move (cur);
                else                         state.slotB = std::move (cur);

                state.activeAbSlot = target;
                const RackSnapshot& dst = (target == 0) ? state.slotA : state.slotB;
                if (dst.valid)
                {
                    for (int i = 0; i < paramCount; ++i)
                        params[static_cast<size_t> (i)].store (dst.outerParams[static_cast<size_t> (i)], std::memory_order_relaxed);
                    state.children = dst.children;
                }
                soloId.clear();
                rebuildAndPublishGraphLocked();
                clearTemporaryMonitorModesLocked();
            }

            void copySlot (int fromSlot, int toSlot)
            {
                std::lock_guard<std::mutex> lock (configMutex);
                if (fromSlot == toSlot)
                    return;
                const RackSnapshot& src = (fromSlot == 0) ? state.slotA : state.slotB;
                RackSnapshot copy = src;
                if (! copy.valid || state.activeAbSlot == fromSlot)
                {
                    for (int i = 0; i < paramCount; ++i)
                        copy.outerParams[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);
                    copy.children = state.children;
                    copy.valid = true;
                }
                if (toSlot == 0) state.slotA = std::move (copy);
                else             state.slotB = std::move (copy);
            }

        private:
            static void applyMacrosToSlot (RuntimeSlot& slot, const std::array<float, paramCount>& outer) noexcept
            {
                if (! slot.processor || ! slot.builtInType)
                    return;
                const auto& sps = paramSpecs (*slot.builtInType);
                for (size_t pi = 0; pi < sps.size(); ++pi)
                {
                    const auto& sp = sps[pi];
                    const float delta = computeMacroDeltaFor (slot.spec.effectType, sp.id, outer);
                    if (std::abs (delta) <= 1.0e-5f)
                        continue;
                    float base = sp.defaultValue;
                    if (const auto it = slot.spec.params.find (sp.id); it != slot.spec.params.end())
                        base = it->second;
                    float off = 0.0f;
                    if (const auto it = slot.spec.macroOffsets.find (sp.id); it != slot.spec.macroOffsets.end())
                        off = it->second;
                    slot.processor->setParam (static_cast<int> (pi), std::clamp (base + delta + off, sp.min, sp.max));
                }
            }

            std::string generateUniqueChildIdLocked (std::string_view typeId)
            {
                std::string prefix = "s_";
                for (char ch : typeId)
                    if (std::isalnum (static_cast<unsigned char> (ch)))
                        prefix.push_back (static_cast<char> (std::tolower (static_cast<unsigned char> (ch))));
                for (int n = 1; n < 9999; ++n)
                {
                    std::string cand = prefix + "_" + std::to_string (n);
                    const bool used = std::any_of (state.children.begin(), state.children.end(),
                                                   [&] (const auto& c) { return c.childId == cand; });
                    if (! used)
                        return cand;
                }
                return prefix + "_x";
            }

            void clearTemporaryMonitorModesLocked() noexcept
            {
                if (auto* g = activeGraph.load (std::memory_order_acquire))
                {
                    for (int i = 0; i < g->count; ++i)
                        if (g->slots[static_cast<size_t> (i)].builtInType == EffectType::mrSoother
                            && g->slots[static_cast<size_t> (i)].processor)
                            mrSoother::setAuditionMode (*g->slots[static_cast<size_t> (i)].processor,
                                                        mrSoother::AuditionMode::normal);
                }
            }

            void rebuildAndPublishGraph()
            {
                std::lock_guard<std::mutex> lock (configMutex);
                rebuildAndPublishGraphLocked();
            }

            void rebuildAndPublishGraphLocked()
            {
                auto next = std::make_unique<RuntimeGraph>();
                next->prepareBuffers (sr, maxBlock);
                next->count = std::min (maxSlots, static_cast<int> (state.children.size()));
                next->soloIndex = -1;

                for (int i = 0; i < next->count; ++i)
                {
                    auto& slot = next->slots[static_cast<size_t> (i)];
                    slot.spec = state.children[static_cast<size_t> (i)];
                    slot.autoMacroEnable = slot.spec.bypassed && slot.spec.macroLinked && ! slot.spec.locked
                                           && (slot.spec.effectType != "mrSoother");
                    if (! soloId.empty() && slot.spec.childId == soloId)
                        next->soloIndex = i;

                    if (slot.spec.opaqueUnknown)
                        continue;

                    if (slot.spec.effectType == reverseSwellTypeId)
                    {
                        slot.isReverseSwell = true;
                        continue;
                    }

                    if (const auto et = effectTypeFromString (slot.spec.effectType); et && *et != EffectType::mrVocalStudio)
                    {
                        slot.builtInType = *et;
                        slot.processor = createEffect (*et);
                        if (slot.processor)
                        {
                            slot.processor->prepare (sr, maxBlock);
                            const auto& sps = paramSpecs (*et);
                            for (size_t pi = 0; pi < sps.size(); ++pi)
                            {
                                float v = sps[pi].defaultValue;
                                if (const auto it = slot.spec.params.find (sps[pi].id); it != slot.spec.params.end())
                                    v = std::clamp (it->second, sps[pi].min, sps[pi].max);
                                slot.processor->setParam (static_cast<int> (pi), v);
                            }
                            if (! slot.spec.childState.empty())
                                slot.processor->loadState (slot.spec.childState);
                        }
                    }
                }

                std::array<float, paramCount> outer {};
                for (int i = 0; i < paramCount; ++i)
                    outer[static_cast<size_t> (i)] = params[static_cast<size_t> (i)].load (std::memory_order_relaxed);
                (void) next->computeTotalLatency (outer[trackingModeIndex] > 0.5f, outer, nullptr);

                RuntimeGraph* old = activeGraph.exchange (next.release(), std::memory_order_acq_rel);
                if (old != nullptr)
                    retiredGraphs.push_back (old);

                // Reclaim retired graphs safely when audio callback is not inside process()
                if (audioInFlight.load (std::memory_order_acquire) == 0 && retiredGraphs.size() > 2)
                {
                    for (size_t i = 0; i + 2 < retiredGraphs.size(); ++i)
                        delete retiredGraphs[i];
                    retiredGraphs.erase (retiredGraphs.begin(), retiredGraphs.end() - 2);
                }
            }

            mutable std::mutex configMutex;
            RackState state;
            std::string soloId;
            double sr = 48000.0;
            int maxBlock = 512;

            std::atomic<RuntimeGraph*> activeGraph { nullptr };
            std::atomic<int> audioInFlight { 0 };
            std::vector<RuntimeGraph*> retiredGraphs;

            VocalStabilizerStage stabilizer;
            AdaptiveBreathStage breathStage;

            std::atomic<bool> bypassedFlag { false };
            std::atomic<double> transportBeat { 0.0 };
            std::atomic<bool> transportPlaying { false };

            std::atomic<bool> linkedHasKey { false };
            std::atomic<int> linkedTonic { 0 };
            std::atomic<int> linkedModeId { 0 };
            std::atomic<std::uint16_t> linkedKeyMask { 0x0FFFu };

            float inRmsStateL = 0.0f, inRmsStateR = 0.0f;
            float outRmsStateL = 0.0f, outRmsStateR = 0.0f;
            float inPeakL = 0.0f, inPeakR = 0.0f, outPeakL = 0.0f, outPeakR = 0.0f;
            std::atomic<bool> clipL { false }, clipR { false };

            float lmInEnergy = 0.0f, lmOutEnergy = 0.0f;
            float lmFrozenDb = 0.0f;
            bool lmFrozen = false, lmRefusedSilence = false;
            float soloFade = 1.0f;

            std::array<float, waveformPoints> waveInRing {}, waveOutRing {};
            int waveWritePos = 0;

            std::array<Telemetry, 2> telemetryBuf {};
            std::atomic<int> telemetryIndex { 0 };
        };
    } // anonymous namespace

    // ==============================================================================================
    // Public API
    // ==============================================================================================
    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> list {
            // 0..17 Globals
            { "inputTrimDb",        "Input Trim",       "dB", -24.0f, 24.0f,   0.0f, false, false, nullptr },
            { "outputTrimDb",       "Output Trim",      "dB", -24.0f, 24.0f,   0.0f, false, false, nullptr },
            { "ceilingEnabled",     "Ceiling",          "",     0.0f,  1.0f,   0.0f, false, true,  nullptr },
            { "ceilingDb",          "Ceiling Level",    "dB",  -6.0f,  0.0f,  -1.0f, false, false, nullptr },
            { "trackingMode",       "Mode",             "",     0.0f,  1.0f,   0.0f, false, false, "Mixing|Tracking" },
            { "analyzerMix",        "Analyzer Mix",     "%",    0.0f, 100.0f, 100.0f, false, false, nullptr },
            { "matchStrength",      "Match Strength",   "%",    0.0f, 100.0f, 100.0f, false, false, nullptr },
            { "levelMatchAudition", "Level Match",      "",     0.0f,  1.0f,   0.0f, false, true,  nullptr },
            { "voiceRegister",      "Register",         "",     0.0f,  3.0f,   0.0f, false, false, "Auto|Low|Mid|High" },
            { "followSongKey",      "Follow Song Key",  "",     0.0f,  1.0f,   1.0f, false, true,  nullptr },
            { "manualKey",          "Key",              "",     0.0f, 11.0f,   0.0f, false, false, "C|C#|D|D#|E|F|F#|G|G#|A|A#|B" },
            { "manualScale",        "Scale",            "",     0.0f, 10.0f,   1.0f, false, false, "Chromatic|Major|Minor|Dorian|Phrygian|Lydian|Mixolydian|Harmonic Minor|Melodic Minor|Pentatonic Major|Pentatonic Minor" },
            { "stabilizerStrength", "Stabilizer",       "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "stabilizerSpeed",    "Stabilizer Speed", "ms",  10.0f, 500.0f, 120.0f, true, false, nullptr },
            { "breathAttenDb",      "Breath Atten",     "dB",   0.0f,  24.0f,  0.0f, false, false, nullptr },
            { "breathSens",         "Breath Sens",      "%",    0.0f, 100.0f, 50.0f, false, false, nullptr },
            { "swellAmount",        "Swell Amount",     "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "stutterRate",        "Stutter Rate",     "",     0.0f,  3.0f,   2.0f, false, false, "1/4|1/8|1/16|1/32" },

            // 18..23 Primary Macro Bank
            { "macroWarmth",        "Warmth",           "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroPresence",      "Presence",         "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroAir",           "Air",              "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroComp",          "Comp",             "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroDeEsser",       "De-Esser",         "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroDrive",         "Drive",            "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },

            // 24..29 Creative Macro Bank
            { "macroTune",          "Tune",             "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroWidth",         "Width",            "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroSpace",         "Space",            "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroPunch",         "Punch",            "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroMotion",        "Motion",           "%",    0.0f, 100.0f,  0.0f, false, false, nullptr },
            { "macroMix",           "Mix",              "%",    0.0f, 100.0f, 100.0f, false, false, nullptr }
        };
        return list;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrVocalStudioEffect>();
    }

    Telemetry readTelemetry (const Effect& fx) noexcept
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return {};
        return static_cast<const MrVocalStudioEffect&> (fx).readTel();
    }

    bool isAllowedChildType (std::string_view typeId) noexcept
    {
        if (isForbiddenTypeName (typeId))
            return false;
        if (typeId == reverseSwellTypeId)
            return true;
        const auto et = effectTypeFromString (typeId);
        return et.has_value() && *et != EffectType::mrVocalStudio;
    }

    RackState defaultRackState()
    {
        RackState rs;
        rs.schemaVersion = 1;
        rs.activeWorkspace = 0;
        rs.activeMacroBank = 0;
        rs.activeAbSlot = 0;

        auto makeStage = [] (const char* id, const char* type, const char* label, bool linked) -> ChildNodeSpec
        {
            ChildNodeSpec c;
            c.childId = id;
            c.effectType = type;
            c.label = label;
            c.bypassed = true;
            c.macroLinked = linked;
            c.locked = false;
            if (const auto et = effectTypeFromString (type))
                for (const auto& sp : paramSpecs (*et))
                    c.params[sp.id] = sp.defaultValue;
            return c;
        };

        rs.children = {
            makeStage ("s01_pitch",    "mrAutoPitch",   "01 PitchTune",    true),
            makeStage ("s02_gate",     "gate",          "02 Gate",         true),
            makeStage ("s03_eq",       "studioEq",      "03 Studio EQ",    true),
            makeStage ("s03b_soother", "mrSoother",     "03b Mr. Soother", false), // Opt-in resonance control
            makeStage ("s04_fet",      "fetCompressor", "04 Mr FET",       true),
            makeStage ("s05_deess",    "deEsser",       "05 De-esser",     true),
            makeStage ("s06_drive",    "saturator",     "06 Drive",        true),
            makeStage ("s07_double",   "mrDoubler",     "07 Double",       true),
            makeStage ("s08_chorus",   "chorus",        "08 Chorus",       true),
            makeStage ("s09_echo",     "echoDelay",     "09 Echo",         true),
            makeStage ("s10_space",    "spaceReverb",   "10 Space",        true),
            makeStage ("s11_swell",    reverseSwellTypeId, "11 Reverse Swell", true),
            makeStage ("s12_limit",    "limiter",       "12 Limit",        true)
        };
        // Initialize Reverse Swell defaults
        auto& sw = rs.children[11].params;
        sw["amount"] = 0.0f;
        sw["lengthMs"] = 360.0f;
        sw["toneHz"] = 3800.0f;
        sw["width"] = 75.0f;
        sw["repeats"] = 25.0f;
        sw["stutterEnable"] = 0.0f;
        sw["stutterMix"] = 85.0f;

        return rs;
    }

    RackState readRackState (const Effect& fx)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return defaultRackState();
        return static_cast<const MrVocalStudioEffect&> (fx).readState();
    }

    bool applyRackState (Effect& fx, const RackState& state, std::string* errorOut)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).applyState (state, errorOut);
    }

    std::string insertChild (Effect& fx, std::string_view effectType, int insertIndex, std::string* errorOut)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return {};
        return static_cast<MrVocalStudioEffect&> (fx).insertChildStage (effectType, insertIndex, errorOut);
    }

    bool removeChild (Effect& fx, std::string_view childId)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).removeChildStage (childId);
    }

    bool moveChild (Effect& fx, std::string_view childId, int newIndex)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).moveChildStage (childId, newIndex);
    }

    std::string duplicateChild (Effect& fx, std::string_view childId, std::string* errorOut)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return {};
        return static_cast<MrVocalStudioEffect&> (fx).duplicateChildStage (childId, errorOut);
    }

    bool replaceChild (Effect& fx, std::string_view childId, std::string_view newEffectType, std::string* errorOut)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).replaceChildStage (childId, newEffectType, errorOut);
    }

    bool setChildBypass (Effect& fx, std::string_view childId, bool bypassed)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).setChildBypassed (childId, bypassed);
    }

    bool setChildLocked (Effect& fx, std::string_view childId, bool locked)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).setChildLock (childId, locked);
    }

    bool setChildParam (Effect& fx, std::string_view childId, std::string_view paramId, float value)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).setChildParameter (childId, paramId, value);
    }

    std::optional<float> getChildParam (const Effect& fx, std::string_view childId, std::string_view paramId)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return std::nullopt;
        return static_cast<const MrVocalStudioEffect&> (fx).getChildParameter (childId, paramId);
    }

    bool setChildState (Effect& fx, std::string_view childId, std::string_view childStateBlob)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).setChildStateBlob (childId, childStateBlob);
    }

    std::string getChildState (const Effect& fx, std::string_view childId)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return {};
        return static_cast<const MrVocalStudioEffect&> (fx).getChildStateBlob (childId);
    }

    bool setChildMacroLinked (Effect& fx, std::string_view childId, bool linked)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).setChildLinked (childId, linked);
    }

    bool applyChildPreset (Effect& fx, std::string_view childId, std::string_view presetId)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return false;
        return static_cast<MrVocalStudioEffect&> (fx).applyChildPresetById (childId, presetId);
    }

    float effectiveChildParam (const Effect& fx, std::string_view childId, std::string_view paramId)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return 0.0f;
        return static_cast<const MrVocalStudioEffect&> (fx).computeEffectiveChildParam (childId, paramId);
    }

    void setBypass (Effect& fx, bool bypassed) noexcept
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).setBypassFlag (bypassed);
    }

    bool isBypassed (const Effect& fx) noexcept
    {
        return fx.type() == EffectType::mrVocalStudio && static_cast<const MrVocalStudioEffect&> (fx).getBypassFlag();
    }

    void resetClip (Effect& fx) noexcept
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).resetClips();
    }

    void setSoloChild (Effect& fx, std::string_view childId)
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).setSolo (childId);
    }

    std::string soloChildId (const Effect& fx)
    {
        if (fx.type() != EffectType::mrVocalStudio)
            return {};
        return static_cast<const MrVocalStudioEffect&> (fx).getSolo();
    }

    void setSootherAudition (Effect& fx, std::string_view childId, mrSoother::AuditionMode mode, int listenBand)
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).setSootherAud (childId, mode, listenBand);
    }

    void clearTemporaryMonitorModes (Effect& fx) noexcept
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).clearMonitors();
    }

    void applyLinkedSongKey (Effect& fx, bool hasSongKey, int tonic, int modeId, std::uint16_t mask) noexcept
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).setLinkedKey (hasSongKey, tonic, modeId, mask);
    }

    void captureAbSlot (Effect& fx, int slot)
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).captureSlot (slot);
    }

    void switchAbSlot (Effect& fx, int slot)
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).switchSlot (slot);
    }

    void copyAbSlot (Effect& fx, int fromSlot, int toSlot)
    {
        if (fx.type() == EffectType::mrVocalStudio)
            static_cast<MrVocalStudioEffect&> (fx).copySlot (fromSlot, toSlot);
    }

    bool isKeyOrFollowParamId (std::string_view paramId) noexcept
    {
        return paramId == "followSongKey" || paramId == "manualKey" || paramId == "manualScale";
    }

    // ---- Atomic Printable-ASCII State Codec (0x20..0x7E, <= 64 KB) -------------------------------
    namespace
    {
        [[nodiscard]] std::string encodeChild (const ChildNodeSpec& c)
        {
            std::string s;
            s += c.childId;
            s += ",";
            s += c.effectType;
            s += ",";
            s += toHex (c.label);
            s += ",";
            s += (c.bypassed ? "1" : "0");
            s += (c.macroLinked ? "1" : "0");
            s += (c.locked ? "1" : "0");
            s += (c.opaqueUnknown ? "1" : "0");
            s += ",";
            // Sparse param encoding: store only params that differ from default (keeps blob compact & < 64 KB)
            const auto et = effectTypeFromString (c.effectType);
            bool firstP = true;
            for (const auto& [k, v] : c.params)
            {
                if (et)
                {
                    const int idx = paramIndex (*et, k);
                    if (idx >= 0 && std::abs (v - paramSpecs (*et)[static_cast<size_t> (idx)].defaultValue) < 1.0e-5f)
                        continue;
                }
                if (! firstP) s += ";";
                firstP = false;
                s += k;
                s += ":";
                s += formatFloat (v);
            }
            s += ",";
            bool firstO = true;
            for (const auto& [k, v] : c.macroOffsets)
            {
                if (std::abs (v) < 1.0e-5f)
                    continue;
                if (! firstO) s += ";";
                firstO = false;
                s += k;
                s += ":";
                s += formatFloat (v);
            }
            s += ",";
            s += toHex (c.childState);
            return s;
        }

        [[nodiscard]] bool decodeChild (std::string_view text, ChildNodeSpec& out, std::string* warnOut)
        {
            const auto f = splitView (text, ',');
            if (f.size() != 7)
                return false;
            if (! isSafeIdToken (f[0]))
                return false;
            if (isForbiddenTypeName (f[1]))
                return false;

            ChildNodeSpec c;
            c.childId = std::string (f[0]);
            c.effectType = std::string (f[1]);
            if (! fromHex (f[2], c.label))
                return false;
            if (f[3].size() != 4)
                return false;
            c.bypassed      = (f[3][0] == '1');
            c.macroLinked   = (f[3][1] == '1');
            c.locked        = (f[3][2] == '1');
            c.opaqueUnknown = (f[3][3] == '1');

            const bool allowed = isAllowedChildType (c.effectType);
            if (! allowed)
            {
                // Preserve well-formed future unknown node as bypassed opaque data with warning
                if (! isSafeIdToken (c.effectType))
                    return false;
                c.opaqueUnknown = true;
                c.bypassed = true;
                if (warnOut != nullptr)
                    *warnOut = "Preserved unknown future node '" + c.effectType + "' as bypassed.";
            }

            if (const auto et = effectTypeFromString (c.effectType))
            {
                for (const auto& sp : paramSpecs (*et))
                    c.params[sp.id] = sp.defaultValue;
            }

            if (! f[4].empty())
            {
                for (const auto kv : splitView (f[4], ';'))
                {
                    const size_t sep = kv.find (':');
                    if (sep == std::string_view::npos)
                        return false;
                    const auto k = kv.substr (0, sep);
                    float v = 0.0f;
                    if (! isSafeIdToken (k) || ! parseFloat (kv.substr (sep + 1), v))
                        return false;
                    if (const auto et = effectTypeFromString (c.effectType))
                    {
                        const int idx = paramIndex (*et, k);
                        if (idx >= 0)
                        {
                            const auto& sp = paramSpecs (*et)[static_cast<size_t> (idx)];
                            v = std::clamp (v, sp.min, sp.max);
                        }
                    }
                    c.params[std::string (k)] = v;
                }
            }

            if (! f[5].empty())
            {
                for (const auto kv : splitView (f[5], ';'))
                {
                    const size_t sep = kv.find (':');
                    if (sep == std::string_view::npos)
                        return false;
                    const auto k = kv.substr (0, sep);
                    float v = 0.0f;
                    if (! isSafeIdToken (k) || ! parseFloat (kv.substr (sep + 1), v))
                        return false;
                    c.macroOffsets[std::string (k)] = v;
                }
            }

            if (! fromHex (f[6], c.childState))
                return false;
            out = std::move (c);
            return true;
        }

        [[nodiscard]] std::string encodeSnapshot (const RackSnapshot& snap)
        {
            if (! snap.valid)
                return {};
            std::string s = "1!";
            for (int i = 0; i < paramCount; ++i)
            {
                if (i > 0) s += ";";
                s += formatFloat (snap.outerParams[static_cast<size_t> (i)]);
            }
            s += "!";
            for (size_t i = 0; i < snap.children.size(); ++i)
            {
                if (i > 0) s += "~";
                s += encodeChild (snap.children[i]);
            }
            return toHex (s);
        }

        [[nodiscard]] bool decodeSnapshot (std::string_view hexText, RackSnapshot& out, std::string* warnOut)
        {
            out = RackSnapshot {};
            if (hexText.empty())
                return true;
            std::string raw;
            if (! fromHex (hexText, raw))
                return false;
            const auto parts = splitView (raw, '!');
            if (parts.size() != 3 || parts[0] != "1")
                return false;
            const auto pVals = splitView (parts[1], ';');
            if (pVals.size() != static_cast<size_t> (paramCount))
                return false;
            for (int i = 0; i < paramCount; ++i)
            {
                float v = 0.0f;
                if (! parseFloat (pVals[static_cast<size_t> (i)], v))
                    return false;
                out.outerParams[static_cast<size_t> (i)] = v;
            }
            if (! parts[2].empty())
            {
                const auto chList = splitView (parts[2], '~');
                if (chList.size() > static_cast<size_t> (maxSlots))
                    return false;
                for (const auto item : chList)
                {
                    ChildNodeSpec c;
                    if (! decodeChild (item, c, warnOut))
                        return false;
                    out.children.push_back (std::move (c));
                }
            }
            out.valid = true;
            return true;
        }
    }

    std::string encodeState (const RackState& state)
    {
        std::string out = "MVS1|v=1";
        out += "|ws=" + std::to_string (std::clamp (state.activeWorkspace, 0, 5));
        out += "|mb=" + std::to_string (std::clamp (state.activeMacroBank, 0, 1));
        out += "|ab=" + std::to_string (std::clamp (state.activeAbSlot, 0, 1));
        out += "|pr=" + toHex (state.activePresetId);
        out += "|sp=" + toHex (state.singerProfileName);
        out += "|cf=" + toHex (state.customFlowEncoded);
        out += "|ch=";
        const size_t n = std::min (state.children.size(), static_cast<size_t> (maxSlots));
        for (size_t i = 0; i < n; ++i)
        {
            if (i > 0) out += "~";
            out += encodeChild (state.children[i]);
        }
        const std::string sa = encodeSnapshot (state.slotA);
        const std::string sb = encodeSnapshot (state.slotB);
        if (out.size() + sa.size() + sb.size() + 24 <= static_cast<size_t> (maxStateBytes))
        {
            if (! sa.empty()) out += "|sa=" + sa;
            if (! sb.empty()) out += "|sb=" + sb;
        }
        return out;
    }

    bool decodeState (std::string_view text, RackState& out, std::string* warningOrErrorOut)
    {
        if (text.empty() || text.size() > static_cast<size_t> (maxStateBytes) || ! isPrintableAscii (text))
        {
            if (warningOrErrorOut) *warningOrErrorOut = "Invalid or oversized Mr. Vocal Studio state.";
            return false;
        }
        const auto tokens = splitView (text, '|');
        if (tokens.size() < 2 || tokens[0] != "MVS1")
        {
            if (warningOrErrorOut) *warningOrErrorOut = "Missing MVS1 header.";
            return false;
        }

        RackState parsed;
        parsed.children.clear();
        bool sawVersion = false;
        bool sawChildren = false;

        for (size_t i = 1; i < tokens.size(); ++i)
        {
            const auto tok = tokens[i];
            const size_t eq = tok.find ('=');
            if (eq == std::string_view::npos)
                return false;
            const auto key = tok.substr (0, eq);
            const auto val = tok.substr (eq + 1);

            if (key == "v")
            {
                int v = 0;
                if (! parseInt (val, v) || v != 1)
                {
                    if (warningOrErrorOut) *warningOrErrorOut = "Unsupported schema version.";
                    return false;
                }
                parsed.schemaVersion = v;
                sawVersion = true;
            }
            else if (key == "ws")
            {
                int v = 0;
                if (! parseInt (val, v)) return false;
                parsed.activeWorkspace = std::clamp (v, 0, 5);
            }
            else if (key == "mb")
            {
                int v = 0;
                if (! parseInt (val, v)) return false;
                parsed.activeMacroBank = std::clamp (v, 0, 1);
            }
            else if (key == "ab")
            {
                int v = 0;
                if (! parseInt (val, v)) return false;
                parsed.activeAbSlot = std::clamp (v, 0, 1);
            }
            else if (key == "pr")
            {
                if (! fromHex (val, parsed.activePresetId)) return false;
            }
            else if (key == "sp")
            {
                if (! fromHex (val, parsed.singerProfileName)) return false;
            }
            else if (key == "cf")
            {
                if (! fromHex (val, parsed.customFlowEncoded)) return false;
            }
            else if (key == "ch")
            {
                sawChildren = true;
                if (! val.empty())
                {
                    const auto chList = splitView (val, '~');
                    if (chList.size() > static_cast<size_t> (maxSlots))
                    {
                        if (warningOrErrorOut) *warningOrErrorOut = "Too many child stages (max 16).";
                        return false;
                    }
                    std::set<std::string> ids;
                    for (const auto item : chList)
                    {
                        ChildNodeSpec c;
                        if (! decodeChild (item, c, warningOrErrorOut))
                            return false;
                        if (! ids.insert (c.childId).second)
                        {
                            if (warningOrErrorOut) *warningOrErrorOut = "Duplicate child ID in state.";
                            return false;
                        }
                        parsed.children.push_back (std::move (c));
                    }
                }
            }
            else if (key == "sa")
            {
                if (! decodeSnapshot (val, parsed.slotA, warningOrErrorOut))
                    return false;
            }
            else if (key == "sb")
            {
                if (! decodeSnapshot (val, parsed.slotB, warningOrErrorOut))
                    return false;
            }
        }

        if (! sawVersion || ! sawChildren)
            return false;
        out = std::move (parsed);
        return true;
    }
}
