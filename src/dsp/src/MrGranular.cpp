#include <ms/dsp/MrGranular.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace ms::dsp::granular
{
    namespace
    {
        constexpr double twoPi = 6.28318530717958647692;
        constexpr double captureSeconds = 2.0;
        constexpr int maxSerializedFrames = 96000;   // <= 2.0 s @ 48 kHz (downsampled if >48 kHz for bounded project size)

        std::string base64Encode (const std::uint8_t* data, size_t len)
        {
            static constexpr char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out;
            out.reserve (((len + 2) / 3) * 4);
            for (size_t i = 0; i < len; i += 3)
            {
                const std::uint32_t b0 = data[i];
                const std::uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0u;
                const std::uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0u;
                const std::uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
                out.push_back (tbl[(triple >> 18) & 0x3fu]);
                out.push_back (tbl[(triple >> 12) & 0x3fu]);
                out.push_back (i + 1 < len ? tbl[(triple >> 6) & 0x3fu] : '=');
                out.push_back (i + 2 < len ? tbl[triple & 0x3fu] : '=');
            }
            return out;
        }

        bool base64Decode (std::string_view in, std::vector<std::uint8_t>& out)
        {
            auto val = [] (char c) noexcept -> int
            {
                if (c >= 'A' && c <= 'Z') return c - 'A';
                if (c >= 'a' && c <= 'z') return c - 'a' + 26;
                if (c >= '0' && c <= '9') return c - '0' + 52;
                if (c == '+') return 62;
                if (c == '/') return 63;
                return -1;
            };
            out.clear();
            if (in.empty() || (in.size() % 4) != 0)
                return false;
            out.reserve ((in.size() / 4) * 3);
            for (size_t i = 0; i < in.size(); i += 4)
            {
                const int v0 = val (in[i]);
                const int v1 = val (in[i + 1]);
                const int v2 = in[i + 2] == '=' ? -2 : val (in[i + 2]);
                const int v3 = in[i + 3] == '=' ? -2 : val (in[i + 3]);
                if (v0 < 0 || v1 < 0 || v2 == -1 || v3 == -1)
                    return false;
                const std::uint32_t t = (static_cast<std::uint32_t> (v0) << 18)
                                      | (static_cast<std::uint32_t> (v1) << 12)
                                      | (static_cast<std::uint32_t> (v2 >= 0 ? v2 : 0) << 6)
                                      | static_cast<std::uint32_t> (v3 >= 0 ? v3 : 0);
                out.push_back (static_cast<std::uint8_t> ((t >> 16) & 0xffu));
                if (v2 >= 0) out.push_back (static_cast<std::uint8_t> ((t >> 8) & 0xffu));
                if (v3 >= 0) out.push_back (static_cast<std::uint8_t> (t & 0xffu));
            }
            return true;
        }

        struct GrainVoice
        {
            bool active = false;
            double readPos = 0.0;
            double rate = 1.0;
            int age = 0;
            int length = 1;
            float panL = 0.7071f;
            float panR = 0.7071f;
        };

        struct CaptureSnapshot
        {
            double sampleRate = 48000.0;
            int frames = 0;
            int writeHead = 0;
            std::vector<float> left;
            std::vector<float> right;
        };

        class MrGranularEffect final : public Effect
        {
        public:
            MrGranularEffect() : Effect (EffectType::mrGranular)
            {
                ringL.assign (static_cast<size_t> (96000), 0.0f);
                ringR.assign (static_cast<size_t> (96000), 0.0f);
                pubSnap.left.assign (static_cast<size_t> (96000), 0.0f);
                pubSnap.right.assign (static_cast<size_t> (96000), 0.0f);
                ringCapacity = 96000;
            }

            void prepare (double sr, int /*maximumBlockSize*/) override
            {
                sampleRate = sr > 0.0 ? sr : 48000.0;
                const int cap = std::clamp (static_cast<int> (std::ceil (sampleRate * captureSeconds)), 4096, maxRingFramesCap);
                ringCapacity = cap;
                ringL.assign (static_cast<size_t> (cap), 0.0f);
                ringR.assign (static_cast<size_t> (cap), 0.0f);
                pubSnap.left.assign (static_cast<size_t> (cap), 0.0f);
                pubSnap.right.assign (static_cast<size_t> (cap), 0.0f);
                pubSnap.frames = 0;
                pubSnap.writeHead = 0;
                pubSnap.sampleRate = sampleRate;
                pubState.store (0, std::memory_order_release);

                writeHead = 0;
                capturedFrames = 0;
                captureFromState = false;
                wasHolding = false;
                // If loadState() was called before prepare(), apply it now cleanly.
                if (loadReady.load (std::memory_order_acquire) == 1)
                    applyPendingLoad();
                reset();
            }

            void reset() noexcept override
            {
                // Apply any queued loadState() first so reset() right before offline render keeps restored capture.
                if (loadReady.load (std::memory_order_acquire) == 1)
                    applyPendingLoad();

                for (auto& v : voices)
                    v = {};

                const bool holdOn = param (pHold) >= 0.5f;
                if (! holdOn && ! captureFromState)
                {
                    std::fill (ringL.begin(), ringL.end(), 0.0f);
                    std::fill (ringR.begin(), ringR.end(), 0.0f);
                    writeHead = 0;
                    capturedFrames = 0;
                    for (auto& bin : uiEnvelope)
                        bin.store (0.0f, std::memory_order_relaxed);
                }

                reseedPrng();
                spawnCountdown = 0.0;
                mixSmoothed = std::clamp (param (pMix) * 0.01f, 0.0f, 1.0f);
                mixPrimed = false;
                updateTelemetryAtomics (holdOn, 0);
            }

            [[nodiscard]] std::string saveState() const override
            {
                // Lock-free acquire of published snapshot (state 2 -> 3 while reading, restored to 2).
                int expected = 2;
                if (! pubState.compare_exchange_strong (expected, 3, std::memory_order_acq_rel, std::memory_order_acquire))
                    return {};

                std::string encoded;
                const int ringLen = static_cast<int> (pubSnap.left.size());
                if (pubSnap.frames > 0 && pubSnap.frames <= ringLen && ringLen > 0)
                {
                    const int srcFrames = pubSnap.frames;
                    const int step = srcFrames > maxSerializedFrames ? 2 : 1;
                    const int outFrames = std::min (maxSerializedFrames, srcFrames / step);
                    const double outSr = pubSnap.sampleRate / static_cast<double> (step);
                    const int outWrite = outFrames;   // stored chronologically: oldest [0] .. newest [outFrames - 1]

                    std::vector<std::uint8_t> pcm;
                    pcm.resize (static_cast<size_t> (outFrames) * 4u);
                    for (int i = 0; i < outFrames; ++i)
                    {
                        const int srcIdx = (pubSnap.writeHead - srcFrames + i * step + ringLen * 2) % ringLen;
                        const auto qL = static_cast<std::int16_t> (std::clamp (std::lround (static_cast<double> (pubSnap.left[static_cast<size_t> (srcIdx)]) * 32767.0), -32768L, 32767L));
                        const auto qR = static_cast<std::int16_t> (std::clamp (std::lround (static_cast<double> (pubSnap.right[static_cast<size_t> (srcIdx)]) * 32767.0), -32768L, 32767L));
                        const size_t o = static_cast<size_t> (i) * 4u;
                        pcm[o + 0] = static_cast<std::uint8_t> (qL & 0xff);
                        pcm[o + 1] = static_cast<std::uint8_t> ((qL >> 8) & 0xff);
                        pcm[o + 2] = static_cast<std::uint8_t> (qR & 0xff);
                        pcm[o + 3] = static_cast<std::uint8_t> ((qR >> 8) & 0xff);
                    }
                    char hdr[96] {};
                    std::snprintf (hdr, sizeof (hdr), "MSGRAN1|%.1f|%d|%d|", outSr, outFrames, outWrite);
                    encoded = std::string (hdr) + base64Encode (pcm.data(), pcm.size());
                }

                pubState.store (2, std::memory_order_release);
                return encoded;
            }

            void publishLoadToAudio (CaptureSnapshot&& snap, bool clearReq)
            {
                // Message-thread side: claim pendingLoad slot safely (0 or 1 -> 2), never blocking audio thread.
                for (int tries = 0; tries < 2000; ++tries)
                {
                    int expected = loadReady.load (std::memory_order_acquire);
                    if (expected == 0 || expected == 1)
                    {
                        if (loadReady.compare_exchange_weak (expected, 2, std::memory_order_acq_rel, std::memory_order_acquire))
                        {
                            pendingLoad = std::move (snap);
                            loadClearRequested = clearReq;
                            loadReady.store (1, std::memory_order_release);
                            return;
                        }
                    }
                }
            }

            void loadState (std::string_view state) override
            {
                if (state.empty())
                {
                    publishLoadToAudio ({}, true);
                    return;
                }

                // Parse MSGRAN1|<sr>|<frames>|<writeHead>|<base64>
                if (state.rfind ("MSGRAN1|", 0) != 0)
                    return;
                size_t p1 = state.find ('|', 8);
                if (p1 == std::string_view::npos) return;
                size_t p2 = state.find ('|', p1 + 1);
                if (p2 == std::string_view::npos) return;
                size_t p3 = state.find ('|', p2 + 1);
                if (p3 == std::string_view::npos) return;

                const double sr = std::strtod (std::string (state.substr (8, p1 - 8)).c_str(), nullptr);
                const int frames = std::atoi (std::string (state.substr (p1 + 1, p2 - p1 - 1)).c_str());
                const int wh = std::atoi (std::string (state.substr (p2 + 1, p3 - p2 - 1)).c_str());
                if (! std::isfinite (sr) || sr < 8000.0 || sr > 384000.0 || frames <= 0 || frames > maxSerializedFrames)
                    return;

                std::vector<std::uint8_t> pcm;
                if (! base64Decode (state.substr (p3 + 1), pcm))
                    return;
                if (pcm.size() != static_cast<size_t> (frames) * 4u)
                    return;

                CaptureSnapshot decoded;
                decoded.sampleRate = sr;
                decoded.frames = frames;
                decoded.writeHead = std::clamp (wh, 0, frames - 1);
                decoded.left.resize (static_cast<size_t> (frames));
                decoded.right.resize (static_cast<size_t> (frames));
                constexpr float inv = 1.0f / 32767.0f;
                for (int i = 0; i < frames; ++i)
                {
                    const size_t o = static_cast<size_t> (i) * 4u;
                    const auto qL = static_cast<std::int16_t> (static_cast<std::uint16_t> (pcm[o + 0]) | (static_cast<std::uint16_t> (pcm[o + 1]) << 8));
                    const auto qR = static_cast<std::int16_t> (static_cast<std::uint16_t> (pcm[o + 2]) | (static_cast<std::uint16_t> (pcm[o + 3]) << 8));
                    decoded.left[static_cast<size_t> (i)] = static_cast<float> (qL) * inv;
                    decoded.right[static_cast<size_t> (i)] = static_cast<float> (qR) * inv;
                }

                publishLoadToAudio (std::move (decoded), false);
            }

            void process (float* left, float* right, int numSamples,
                          const float* /*sidechainL*/, const float* /*sidechainR*/, double /*bpm*/) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0 || ringCapacity <= 0)
                    return;

                if (loadReady.load (std::memory_order_acquire) == 1)
                    applyPendingLoad();

                const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
                const bool holdOn = param (pHold) >= 0.5f;
                const double grainSec = std::clamp (static_cast<double> (param (pGrainMs)), 15.0, 400.0) * 0.001;
                const int grainLen = std::clamp (static_cast<int> (std::lround (grainSec * sr)), 64, ringCapacity - 4);
                const double densityHz = std::clamp (static_cast<double> (param (pDensity)), 1.0, 40.0);
                const double baseInterval = sr / densityHz;
                const double pitchSt = std::clamp (static_cast<double> (param (pPitch)), -24.0, 24.0);
                const double grainRate = std::pow (2.0, pitchSt / 12.0);
                const double positionNorm = std::clamp (static_cast<double> (param (pPosition)) * 0.01, 0.0, 1.0);
                const double spreadNorm = std::clamp (static_cast<double> (param (pSpread)) * 0.01, 0.0, 1.0);
                const float targetMix = std::clamp (param (pMix) * 0.01f, 0.0f, 1.0f);
                const int seedParam = std::clamp (static_cast<int> (std::lround (param (pSeed))), 1, 9999);
                if (seedParam != lastSeedParam)
                {
                    lastSeedParam = seedParam;
                    reseedPrng();
                }

                if (! mixPrimed)
                {
                    mixSmoothed = targetMix;
                    mixPrimed = true;
                }
                const float mixAlpha = static_cast<float> (1.0 - std::exp (-1.0 / (0.012 * sr)));

                // If user releases Hold after loading a persisted capture, live capture resumes.
                if (wasHolding && ! holdOn)
                    captureFromState = false;

                // On Hold rising edge (or when Hold stays on and snapshot not yet published), publish frozen capture lock-free.
                if (holdOn && capturedFrames > 0 && (! wasHolding || pubState.load (std::memory_order_relaxed) == 0))
                    tryPublishSnapshot();
                wasHolding = holdOn;

                int activeCount = 0;

                for (int i = 0; i < numSamples; ++i)
                {
                    const float dryL = std::isfinite (left[i]) ? left[i] : 0.0f;
                    const float dryR = std::isfinite (right[i]) ? right[i] : 0.0f;

                    // 1. Capture into bounded circular ring when Hold is OFF.
                    if (! holdOn)
                    {
                        ringL[static_cast<size_t> (writeHead)] = dryL;
                        ringR[static_cast<size_t> (writeHead)] = dryR;
                        writeHead = (writeHead + 1) % ringCapacity;
                        if (capturedFrames < ringCapacity)
                            ++capturedFrames;
                    }

                    // 2. Spawn new grain deterministically when captured audio exists.
                    spawnCountdown -= 1.0;
                    if (spawnCountdown <= 0.0)
                    {
                        const double jitter = 1.0 + (nextRandSigned() * 0.18 * spreadNorm);
                        spawnCountdown = std::max (32.0, baseInterval * jitter);
                        if (capturedFrames >= 64)
                            spawnGrain (grainLen, grainRate, positionNorm, spreadNorm);
                    }

                    // 3. Accumulate bounded fixed pool of simultaneous grains (<= maxVoices).
                    float wetL = 0.0f;
                    float wetR = 0.0f;
                    int voiceActiveNow = 0;
                    for (auto& v : voices)
                    {
                        if (! v.active)
                            continue;
                        ++voiceActiveNow;
                        const double normAge = static_cast<double> (v.age) / static_cast<double> (v.length);
                        const float win = static_cast<float> (0.5 * (1.0 - std::cos (twoPi * normAge)));

                        float sL = 0.0f, sR = 0.0f;
                        readRingLinear (v.readPos, sL, sR);
                        wetL += sL * win * v.panL;
                        wetR += sR * win * v.panR;

                        v.readPos += v.rate;
                        if (v.readPos >= static_cast<double> (ringCapacity))
                            v.readPos -= static_cast<double> (ringCapacity);
                        else if (v.readPos < 0.0)
                            v.readPos += static_cast<double> (ringCapacity);

                        if (++v.age >= v.length)
                            v.active = false;
                    }
                    activeCount = voiceActiveNow;

                    // Gentle voice-overlap gain normalization + finite safety clamp.
                    const float overlapScale = 1.0f / std::sqrt (std::max (1.0f, static_cast<float> (densityHz * grainSec * 0.5)));
                    wetL = std::tanh (wetL * overlapScale);
                    wetR = std::tanh (wetR * overlapScale);

                    mixSmoothed += (targetMix - mixSmoothed) * mixAlpha;
                    const float outL = dryL * (1.0f - mixSmoothed) + wetL * mixSmoothed;
                    const float outR = dryR * (1.0f - mixSmoothed) + wetR * mixSmoothed;
                    left[i]  = std::isfinite (outL) ? outL : 0.0f;
                    right[i] = std::isfinite (outR) ? outR : 0.0f;
                }

                // Refresh compact 64-bin UI waveform envelope cheaply on block boundary (no allocs).
                if (++envRefreshCounter >= 4 || holdOn)
                {
                    envRefreshCounter = 0;
                    refreshEnvelope();
                }
                updateTelemetryAtomics (holdOn, activeCount);
            }

            [[nodiscard]] int latencySamples() const noexcept override { return 0; }

            [[nodiscard]] Telemetry readTelemetry() const noexcept
            {
                Telemetry t;
                t.holding = telHolding.load (std::memory_order_relaxed);
                t.hasCapture = telHasCapture.load (std::memory_order_relaxed);
                t.captureMissing = t.holding && ! t.hasCapture;
                t.activeVoices = telActiveVoices.load (std::memory_order_relaxed);
                t.capturedSeconds = telCapturedSeconds.load (std::memory_order_relaxed);
                t.bufferSeconds = static_cast<float> (captureSeconds);
                for (size_t i = 0; i < waveformBins; ++i)
                    t.envelope[i] = uiEnvelope[i].load (std::memory_order_relaxed);
                return t;
            }

        private:
            void reseedPrng() noexcept
            {
                const auto s = static_cast<std::uint32_t> (std::clamp (static_cast<int> (std::lround (param (pSeed))), 1, 9999));
                prng = 0x9e3779b9u ^ (s * 0x85ebca6bu);
                if (prng == 0u)
                    prng = 0x12345678u;
                lastSeedParam = static_cast<int> (s);
            }

            // Deterministic xorshift32 in [0, 1)
            double nextRandUnit() noexcept
            {
                std::uint32_t x = prng;
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                prng = x;
                return static_cast<double> (x & 0x00ffffffu) / static_cast<double> (0x01000000u);
            }

            double nextRandSigned() noexcept
            {
                return nextRandUnit() * 2.0 - 1.0;
            }

            void readRingLinear (double pos, float& outL, float& outR) const noexcept
            {
                double wrapped = std::fmod (pos, static_cast<double> (ringCapacity));
                if (wrapped < 0.0)
                    wrapped += static_cast<double> (ringCapacity);
                const int i0 = static_cast<int> (wrapped) % ringCapacity;
                const int i1 = (i0 + 1) % ringCapacity;
                const float frac = static_cast<float> (wrapped - std::floor (wrapped));
                outL = ringL[static_cast<size_t> (i0)] + frac * (ringL[static_cast<size_t> (i1)] - ringL[static_cast<size_t> (i0)]);
                outR = ringR[static_cast<size_t> (i0)] + frac * (ringR[static_cast<size_t> (i1)] - ringR[static_cast<size_t> (i0)]);
            }

            void spawnGrain (int grainLen, double grainRate, double positionNorm, double spreadNorm) noexcept
            {
                // Pick first inactive voice, or steal oldest voice cleanly (bounded <= maxVoices).
                GrainVoice* target = &voices[0];
                for (auto& v : voices)
                {
                    if (! v.active)
                    {
                        target = &v;
                        break;
                    }
                    if (v.age > target->age)
                        target = &v;
                }

                const int avail = std::max (64, std::min (capturedFrames, ringCapacity));
                const double grainSpan = std::min (static_cast<double> (avail - 4), static_cast<double> (grainLen) * std::max (1.0, grainRate));
                const double usableBack = std::max (4.0, static_cast<double> (avail) - grainSpan - 4.0);
                const double scatteredPos = std::clamp (positionNorm + nextRandSigned() * 0.25 * spreadNorm, 0.0, 1.0);
                const double backOffset = grainSpan + scatteredPos * usableBack;

                double startPos = static_cast<double> (writeHead) - backOffset;
                while (startPos < 0.0)
                    startPos += static_cast<double> (ringCapacity);
                startPos = std::fmod (startPos, static_cast<double> (ringCapacity));

                const double pan = 0.5 + nextRandSigned() * 0.45 * spreadNorm;   // 0..1
                const double angle = std::clamp (pan, 0.0, 1.0) * (twoPi * 0.25);

                target->active = true;
                target->readPos = startPos;
                target->rate = grainRate;
                target->age = 0;
                target->length = grainLen;
                target->panL = static_cast<float> (std::cos (angle));
                target->panR = static_cast<float> (std::sin (angle));
            }

            void tryPublishSnapshot() noexcept
            {
                int expected = pubState.load (std::memory_order_acquire);
                if (expected == 1 || expected == 3)
                    return;   // busy (saving or writing) — retry next block without blocking audio thread
                if (! pubState.compare_exchange_strong (expected, 1, std::memory_order_acq_rel, std::memory_order_acquire))
                    return;

                const int n = std::min (ringCapacity, static_cast<int> (pubSnap.left.size()));
                std::copy_n (ringL.data(), n, pubSnap.left.data());
                std::copy_n (ringR.data(), n, pubSnap.right.data());
                pubSnap.frames = capturedFrames;
                pubSnap.writeHead = writeHead;
                pubSnap.sampleRate = sampleRate;
                pubState.store (2, std::memory_order_release);
            }

            void applyPendingLoad() noexcept
            {
                int expected = 1;
                if (! loadReady.compare_exchange_strong (expected, 3, std::memory_order_acq_rel, std::memory_order_acquire))
                    return;
                if (loadClearRequested)
                {
                    std::fill (ringL.begin(), ringL.end(), 0.0f);
                    std::fill (ringR.begin(), ringR.end(), 0.0f);
                    writeHead = 0;
                    capturedFrames = 0;
                    captureFromState = false;
                    pubState.store (0, std::memory_order_release);
                    refreshEnvelope();
                    loadReady.store (0, std::memory_order_release);
                    return;
                }

                if (pendingLoad.frames > 0 && ringCapacity > 0)
                {
                    std::fill (ringL.begin(), ringL.end(), 0.0f);
                    std::fill (ringR.begin(), ringR.end(), 0.0f);
                    const double ratio = sampleRate / std::max (1.0, pendingLoad.sampleRate);
                    const int dstFrames = std::clamp (static_cast<int> (std::lround (static_cast<double> (pendingLoad.frames) * ratio)), 1, ringCapacity);
                    for (int i = 0; i < dstFrames; ++i)
                    {
                        const double srcPos = static_cast<double> (i) / ratio;
                        const int s0 = std::clamp (static_cast<int> (srcPos), 0, pendingLoad.frames - 1);
                        const int s1 = std::min (s0 + 1, pendingLoad.frames - 1);
                        const float f = static_cast<float> (srcPos - static_cast<double> (s0));
                        ringL[static_cast<size_t> (i)] = pendingLoad.left[static_cast<size_t> (s0)] + f * (pendingLoad.left[static_cast<size_t> (s1)] - pendingLoad.left[static_cast<size_t> (s0)]);
                        ringR[static_cast<size_t> (i)] = pendingLoad.right[static_cast<size_t> (s0)] + f * (pendingLoad.right[static_cast<size_t> (s1)] - pendingLoad.right[static_cast<size_t> (s0)]);
                    }
                    capturedFrames = dstFrames;
                    writeHead = dstFrames % ringCapacity;
                    captureFromState = true;
                    tryPublishSnapshot();
                    refreshEnvelope();
                }
                loadReady.store (0, std::memory_order_release);
            }

            void refreshEnvelope() noexcept
            {
                if (capturedFrames <= 0 || ringCapacity <= 0)
                {
                    for (auto& bin : uiEnvelope)
                        bin.store (0.0f, std::memory_order_relaxed);
                    return;
                }
                const int avail = std::min (capturedFrames, ringCapacity);
                const int step = std::max (1, avail / (waveformBins * 8));
                for (int b = 0; b < waveformBins; ++b)
                {
                    // Bin 0 = oldest, Bin 63 = most recent (matching right-to-left Position=0 at right edge).
                    const int startOff = (b * avail) / waveformBins;
                    const int endOff = ((b + 1) * avail) / waveformBins;
                    float peak = 0.0f;
                    for (int k = startOff; k < endOff; k += step)
                    {
                        const int idx = (writeHead - avail + k + ringCapacity * 2) % ringCapacity;
                        peak = std::max (peak, std::max (std::fabs (ringL[static_cast<size_t> (idx)]),
                                                         std::fabs (ringR[static_cast<size_t> (idx)])));
                    }
                    uiEnvelope[static_cast<size_t> (b)].store (std::clamp (peak, 0.0f, 1.0f), std::memory_order_relaxed);
                }
            }

            void updateTelemetryAtomics (bool holdOn, int activeNow) noexcept
            {
                telHolding.store (holdOn, std::memory_order_relaxed);
                telHasCapture.store (capturedFrames >= 64, std::memory_order_relaxed);
                telActiveVoices.store (activeNow, std::memory_order_relaxed);
                telCapturedSeconds.store (static_cast<float> (capturedFrames) / static_cast<float> (std::max (1.0, sampleRate)),
                                          std::memory_order_relaxed);
            }

            double sampleRate = 48000.0;
            int ringCapacity = 96000;
            std::vector<float> ringL;
            std::vector<float> ringR;
            int writeHead = 0;
            int capturedFrames = 0;
            bool captureFromState = false;
            bool wasHolding = false;

            std::array<GrainVoice, maxVoices> voices {};
            std::uint32_t prng = 0x12345678u;
            int lastSeedParam = 1337;
            double spawnCountdown = 0.0;
            float mixSmoothed = 0.5f;
            bool mixPrimed = false;
            int envRefreshCounter = 0;

            // Lock-free persistence mailboxes (zero audio-thread blocking/mutexes)
            mutable std::atomic<int> pubState { 0 };   // 0=empty, 1=audio writing, 2=ready, 3=saveState reading
            CaptureSnapshot pubSnap;

            std::atomic<int> loadReady { 0 };          // 0=idle, 1=ready for audio, 2=message thread writing
            CaptureSnapshot pendingLoad;
            bool loadClearRequested = false;

            // Lock-free UI telemetry
            std::atomic<bool> telHolding { false };
            std::atomic<bool> telHasCapture { false };
            std::atomic<int> telActiveVoices { 0 };
            std::atomic<float> telCapturedSeconds { 0.0f };
            std::array<std::atomic<float>, waveformBins> uiEnvelope {};
        };
    }

    Telemetry telemetry (const Effect& fx)
    {
        if (fx.type() != EffectType::mrGranular)
            return {};
        return static_cast<const MrGranularEffect&> (fx).readTelemetry();
    }

    const std::vector<ParamSpec>& specs()
    {
        static const std::vector<ParamSpec> s {
            { "hold",     "Capture Hold", "",    0.0f,    1.0f,    0.0f, false, true,  nullptr },
            { "grainMs",  "Grain Size",   "ms", 15.0f,  400.0f,   90.0f, true,  false, nullptr },
            { "density",  "Density",      "Hz",  1.0f,   40.0f,   12.0f, true,  false, nullptr },
            { "pitch",    "Pitch",        "st",-24.0f,   24.0f,    0.0f, false, false, nullptr },
            { "position", "Position",     "%",   0.0f,  100.0f,   35.0f, false, false, nullptr },
            { "spread",   "Spread",       "%",   0.0f,  100.0f,   45.0f, false, false, nullptr },
            { "mix",      "Mix",          "%",   0.0f,  100.0f,   50.0f, false, false, nullptr },
            { "seed",     "Seed",         "",    1.0f, 9999.0f, 1337.0f, false, false, nullptr }
        };
        return s;
    }

    std::unique_ptr<Effect> create()
    {
        return std::make_unique<MrGranularEffect>();
    }
}
