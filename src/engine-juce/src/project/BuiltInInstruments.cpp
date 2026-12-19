#include "BuiltInInstruments.h"
#include "NoteExpression.h"

#include <ms/dsp/MrInstrumentEngine.h>
#include <ms/dsp/PluckedString.h>

#include <ms/model/DrumStyles.h>

#include <atomic>
#include <cmath>
#include <mutex>

namespace ms::engine
{
    namespace
    {
        constexpr float twoPi = 6.28318530718f;

        /** Topology-preserving state variable filter (Zavalishin / Simper). */
        struct Svf
        {
            float ic1 = 0.0f, ic2 = 0.0f, g = 0.0f, k = 1.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;

            void set (float cutoffHz, float q, float sampleRate) noexcept
            {
                cutoffHz = std::clamp (cutoffHz, 20.0f, sampleRate * 0.45f);
                g = std::tan (3.14159265f * cutoffHz / sampleRate);
                k = 1.0f / q;
                a1 = 1.0f / (1.0f + g * (g + k));
                a2 = g * a1;
                a3 = g * a2;
            }

            void reset() noexcept { ic1 = ic2 = 0.0f; }

            // Returns lowpass; band and high available through the out-params.
            float process (float x, float* band = nullptr, float* high = nullptr) noexcept
            {
                const float v3 = x - ic2;
                const float v1 = a1 * ic1 + a2 * v3;
                const float v2 = ic2 + a2 * ic1 + a3 * v3;
                ic1 = 2.0f * v1 - ic1;
                ic2 = 2.0f * v2 - ic2;
                if (band != nullptr) *band = v1;
                if (high != nullptr) *high = x - k * v1 - v2;
                return v2;
            }
        };

        //==============================================================================
        class DrumInstrument final : public BuiltInInstrument
        {
        public:
            DrumInstrument (model::InstrumentKind k, const std::string& style)
                : kind (k), kick (model::drums::kickVoice (style)), snare (model::drums::snareVoice (style)),
                  hat (model::drums::hatVoice (k, style)), tom (model::drums::tomVoice (style)) {}

            void prepare (double sr) override
            {
                sampleRate = static_cast<float> (sr);
                for (auto& v : voices)
                    v = {};
            }

            void allNotesOff() noexcept override
            {
                for (auto& v : voices)
                    v.active = false;
            }

            void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override
            {
                auto it = events.begin();
                for (int i = 0; i < numSamples; ++i)
                {
                    while (it != events.end() && (*it).samplePosition <= i)
                    {
                        const auto* d = (*it).data;
                        if ((*it).numBytes == 3 && (d[0] & 0xf0) == 0x90 && d[2] > 0)
                            trigger (d[2] / 127.0f);
                        ++it;
                    }

                    float out = 0.0f;
                    for (auto& v : voices)
                        if (v.active)
                            out += renderVoice (v);

                    left[i] += out;
                    right[i] += out;
                }
            }

        private:
            struct Voice
            {
                bool active = false;
                float t = 0.0f, phase = 0.0f, phase2 = 0.0f, velocity = 1.0f;
                Svf filterA, filterB;
            };

            void trigger (float velocity) noexcept
            {
                // Hats choke each other like a real kit; other drums steal the oldest voice.
                Voice* target = &voices[0];
                for (auto& v : voices)
                {
                    if (! v.active) { target = &v; break; }
                    if (v.t > target->t) target = &v;
                }
                if (kind == model::InstrumentKind::hat || kind == model::InstrumentKind::openHat)
                    for (auto& v : voices)
                        v.active = false;

                *target = {};
                target->active = true;
                target->velocity = velocity;

                switch (kind)
                {
                    case model::InstrumentKind::snare:   target->filterA.set (snare.noiseHz, snare.noiseQ, sampleRate);
                                                         if (snare.clapLayer > 0.0f)
                                                             target->filterB.set (1300.0f, 2.2f, sampleRate);
                                                         break;
                    case model::InstrumentKind::hat:
                    case model::InstrumentKind::openHat: target->filterA.set (hat.filterAHz, hat.filterAQ, sampleRate);
                                                         target->filterB.set (hat.filterBHz, hat.filterBQ, sampleRate); break;
                    case model::InstrumentKind::clap:    target->filterA.set (1300.0f, 2.2f, sampleRate); break;
                    default: break;
                }
            }

            float renderVoice (Voice& v) noexcept
            {
                const float dt = 1.0f / sampleRate;
                const float t = v.t;
                float s = 0.0f;
                float decayEnd = 1.0f;

                switch (kind)
                {
                    case model::InstrumentKind::kick:
                    {
                        // Style numbers (ADR-0095); "standard" is the original kick, sample for sample.
                        const float freq = kick.baseHz + kick.sweepHz * std::exp (-t * kick.sweepRate);
                        v.phase += twoPi * freq * dt;
                        const float body = std::sin (v.phase) * std::exp (-t * kick.decay);
                        const float click = noise.next() * std::exp (-t * kick.clickRate) * kick.click;
                        s = std::tanh ((body + click) * kick.drive) * kick.level;
                        decayEnd = kick.length;
                        break;
                    }
                    case model::InstrumentKind::snare:
                    {
                        v.phase += twoPi * snare.toneHz * dt;
                        float band = 0.0f, high = 0.0f;
                        v.filterA.process (noise.next(), &band, &high);
                        float noiseEnv = std::exp (-t * snare.noiseDecay);
                        if (snare.noiseAttack > 0.0f)
                            noiseEnv *= std::min (1.0f, t / snare.noiseAttack);
                        s = std::sin (v.phase) * std::exp (-t * snare.toneDecay) * snare.toneLevel
                          + (high * snare.highMix + band * snare.bandMix) * noiseEnv * snare.noiseLevel;
                        if (snare.clapLayer > 0.0f)
                        {
                            float clapBand = 0.0f;
                            v.filterB.process (noise.next(), &clapBand);
                            float env = 0.0f;
                            for (float burst : { 0.0f, 0.011f, 0.022f })
                                if (t >= burst)
                                    env = std::max (env, std::exp (-(t - burst) * 140.0f));
                            if (t >= 0.022f)
                                env = std::max (env, 0.6f * std::exp (-(t - 0.022f) * 16.0f));
                            s += clapBand * env * 1.6f * snare.clapLayer;
                        }
                        decayEnd = snare.length;
                        break;
                    }
                    case model::InstrumentKind::hat:
                    case model::InstrumentKind::openHat:
                    {
                        float high = 0.0f;
                        v.filterA.process (noise.next(), nullptr, &high);
                        float high2 = 0.0f;
                        v.filterB.process (high, nullptr, &high2);
                        // Style numbers (ADR-0096); "standard" is the original hat.
                        float env = std::exp (-t * hat.rate);
                        if (hat.attack > 0.0f)
                            env *= std::min (1.0f, t / hat.attack);
                        s = (high * 0.7f + high2 * 0.5f) * env * hat.level;
                        if (hat.bell > 0.0f)
                        {
                            v.phase += twoPi * hat.bellHz * dt;
                            s += std::sin (v.phase) * std::exp (-t * 4.0f) * hat.bell;
                        }
                        decayEnd = hat.length;
                        break;
                    }
                    case model::InstrumentKind::clap:
                    {
                        float band = 0.0f;
                        v.filterA.process (noise.next(), &band);
                        // Three quick bursts, then a short tail.
                        float env = 0.0f;
                        for (float burst : { 0.0f, 0.011f, 0.022f })
                            if (t >= burst)
                                env = std::max (env, std::exp (-(t - burst) * 140.0f));
                        if (t >= 0.022f)
                            env = std::max (env, 0.6f * std::exp (-(t - 0.022f) * 16.0f));
                        s = band * env * 1.6f;
                        decayEnd = 0.45f;
                        break;
                    }
                    case model::InstrumentKind::tom:
                    {
                        const float freq = tom.baseHz + tom.sweepHz * std::exp (-t * tom.sweepRate);
                        v.phase += twoPi * freq * dt;
                        if (tom.secondHz > 0.0f)
                        {
                            // Cowbell: two square waves, the second kept in the voice's spare phase.
                            v.phase2 += twoPi * tom.secondHz * dt;
                            const float a = std::sin (v.phase) >= 0.0f ? 1.0f : -1.0f;
                            const float b = std::sin (v.phase2) >= 0.0f ? 1.0f : -1.0f;
                            s = (a + b) * std::exp (-t * tom.decay) * tom.level;
                        }
                        else
                            s = std::sin (v.phase) * std::exp (-t * tom.decay) * tom.level;
                        if (tom.slap > 0.0f)
                            s += noise.next() * std::exp (-t * 200.0f) * tom.slap;
                        decayEnd = tom.length;
                        break;
                    }
                    default: break;
                }

                v.t += dt;
                if (v.t > decayEnd)
                    v.active = false;
                return s * v.velocity;
            }

            model::InstrumentKind kind;
            model::drums::KickVoice kick;
            model::drums::SnareVoice snare;
            model::drums::HatVoice hat;
            model::drums::TomVoice tom;
            float sampleRate = 48000.0f;
            std::array<Voice, 6> voices {};
            NoiseSource noise;
        };

        //==============================================================================
        /** The Studio Synth (ADR-0081): two oscillators with unison, a sub and noise, a state variable
            filter with its own envelope, a volume envelope, one LFO and glide, all from a synth::Patch.
            With the four original presets it renders the same samples the original fixed synth did. */
        class StudioSynth final : public BuiltInInstrument
        {
        public:
            explicit StudioSynth (const model::synth::Patch& p) { applyPatch (p); }

            void setSynthPatch (const model::synth::Patch& p) override
            {
                const std::lock_guard<std::mutex> lock (incomingLock);
                incoming = p;
                patchWaiting.store (true, std::memory_order_release);
            }

            void prepare (double sr) override
            {
                sampleRate = static_cast<float> (sr);
                takeWaitingPatch();
                allNotesOff();
                for (auto& v : voices)
                    v = {};
                resetControllers();
                gain = targetGain();
                pending.clear();
                lastKey = -1;
            }

            void allNotesOff() noexcept override
            {
                for (auto& v : voices)
                {
                    v.sustained = false;
                    if (v.stage != Stage::off)
                        release (v);
                }
            }

            void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override
            {
                takeWaitingPatch();
                auto it = events.begin();
                for (int i = 0; i < numSamples; ++i)
                {
                    while (it != events.end() && (*it).samplePosition <= i)
                    {
                        const auto* d = (*it).data;
                        if (expression::Message m; expression::decode (d, (*it).numBytes, m))
                        {
                            // Per-note properties and glides from the player (ADR-0068).
                            if (! pending.store (m))
                                for (auto& v : voices)
                                    if (v.key == m.key && v.stage != Stage::off)
                                    {
                                        v.glide.setTarget (static_cast<float> (m.semitones()) + v.fine, m.seconds(), sampleRate);
                                        v.gliding = true;
                                    }
                        }
                        else if ((*it).numBytes == 3)
                        {
                            const auto status = d[0] & 0xf0;
                            if (status == 0x90 && d[2] > 0)              noteOn (d[1], d[2] / 127.0f);
                            else if (status == 0x80 || status == 0x90)   noteOff (d[1]);
                            else if (status == 0xb0)                     controller (d[1], d[2]);
                            else if (status == 0xe0)                     setBend (((d[2] & 0x7f) << 7) | (d[1] & 0x7f));
                        }
                        ++it;
                    }

                    // Mod wheel: vibrato up to half a semitone. Gains glide so moves never click.
                    lfoPhase += 5.5f / sampleRate;
                    if (lfoPhase >= 1.0f) lfoPhase -= 1.0f;
                    pitch = bend * (modDepth > 0.0f ? std::pow (2.0f, std::sin (lfoPhase * twoPi) * modDepth * 0.5f / 12.0f) : 1.0f);
                    gain += (targetGain() - gain) * 0.002f;

                    // The patch's LFO. Off (or at zero depth) it changes nothing at all.
                    lfoPitch = lfoCutoff = lfoVolume = 1.0f;
                    float lfoPanL = 1.0f, lfoPanR = 1.0f;
                    if (lfoActive)
                    {
                        patchLfoPhase += patch.lfoRate / sampleRate;
                        if (patchLfoPhase >= 1.0f) patchLfoPhase -= 1.0f;
                        const auto value = lfoValue (patchLfoPhase) * patch.lfoDepth;
                        switch (patch.lfoGoesTo())
                        {
                            case model::synth::LfoTarget::pitch:  lfoPitch = std::exp2 (value * 2.0f / 12.0f); break;    // up to 2 semitones
                            case model::synth::LfoTarget::cutoff: lfoCutoff = std::exp2 (value * 2.0f); break;           // up to 2 octaves
                            case model::synth::LfoTarget::volume: lfoVolume = 1.0f - 0.5f * (patch.lfoDepth - value); break;
                            case model::synth::LfoTarget::pan:    lfoPanL = std::min (1.0f, 1.0f - value); lfoPanR = std::min (1.0f, 1.0f + value); break;
                            case model::synth::LfoTarget::off:    break;
                        }
                    }

                    float l = 0.0f, r = 0.0f;
                    for (auto& v : voices)
                        if (v.stage != Stage::off)
                        {
                            float vl = 0.0f, vr = 0.0f;
                            renderVoice (v, vl, vr);
                            l += vl * v.panL;
                            r += vr * v.panR;
                        }

                    left[i] += l * gain * panL * lfoPanL;
                    right[i] += r * gain * panR * lfoPanR;
                }
            }

        private:
            enum class Stage { off, attack, decay, sustain, release };
            static constexpr int maxCopies = model::synth::maxUnison;

            struct Voice
            {
                Stage stage = Stage::off;
                int key = -1;
                float level = 0.0f, velocity = 0.0f, freq = 440.0f;
                std::array<float, maxCopies> phase1 {}, phase2 {};
                float phaseSub = 0.0f;
                float envFilter = 0.0f, age = 0.0f;
                float releaseAge = -1.0f, filterAtRelease = 0.0f;
                bool sustained = false;   // released while the sustain pedal was down
                float panL = 0.707f, panR = 0.707f;
                Svf filterL, filterR;
                NoiseSource noise;
                // Per-note properties (ADR-0068)
                expression::Glide glide;  // fine pitch, slides and portamento, in semitones
                float fine = 0.0f, pitchRatio = 1.0f;
                float cutoffMul = 1.0f, resonanceMul = 1.0f;
                bool gliding = false;
            };

            static float polyBlep (float t, float dt) noexcept
            {
                if (t < dt)        { t /= dt; return t + t - t * t - 1.0f; }
                if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
                return 0.0f;
            }

            /** One sample of a wave at `phase`, then the phase moves on by `inc`. */
            float oscillator (model::synth::Wave wave, float& phase, float inc, NoiseSource& noise) const noexcept
            {
                float v = 0.0f;
                switch (wave)
                {
                    case model::synth::Wave::saw:
                        v = 2.0f * phase - 1.0f - polyBlep (phase, inc);
                        break;
                    case model::synth::Wave::square:
                    {
                        const auto pw = patch.pulseWidth;
                        auto shifted = phase + 1.0f - pw;
                        if (shifted >= 1.0f) shifted -= 1.0f;
                        v = (phase < pw ? 1.0f : -1.0f) + polyBlep (phase, inc) - polyBlep (shifted, inc);
                        break;
                    }
                    case model::synth::Wave::triangle: v = 4.0f * std::abs (phase - 0.5f) - 1.0f; break;
                    case model::synth::Wave::sine:     v = std::sin (phase * twoPi); break;
                    case model::synth::Wave::noise:    v = noise.next(); break;
                }
                phase += inc;
                if (phase >= 1.0f) phase -= 1.0f;
                return v;
            }

            float lfoValue (float phase) const noexcept
            {
                switch (patch.lfoShape())
                {
                    case model::synth::LfoWave::sine:     return std::sin (phase * twoPi);
                    case model::synth::LfoWave::triangle: return 4.0f * std::abs (phase - 0.5f) - 1.0f;
                    case model::synth::LfoWave::square:   return phase < 0.5f ? 1.0f : -1.0f;
                    case model::synth::LfoWave::saw:      return 2.0f * phase - 1.0f;
                }
                return 0.0f;
            }

            void takeWaitingPatch() noexcept
            {
                if (! patchWaiting.load (std::memory_order_acquire))
                    return;
                if (! incomingLock.try_lock())
                    return;   // the editor is writing; take it next block rather than wait
                const auto next = incoming;
                patchWaiting.store (false, std::memory_order_relaxed);
                incomingLock.unlock();
                applyPatch (next);
            }

            /** Everything that only depends on the patch, worked out once per change. */
            void applyPatch (const model::synth::Patch& p) noexcept
            {
                patch = p;
                copies = patch.voices();
                const auto semi1 = std::exp2 (static_cast<double> (patch.osc1Semi) / 12.0);
                const auto semi2 = std::exp2 (static_cast<double> (patch.osc2Semi) / 12.0);
                const auto norm = 1.0f / std::sqrt (static_cast<float> (copies));
                for (int k = 0; k < copies; ++k)
                {
                    // Copies spread evenly over +-half the unison detune and the stereo spread.
                    const auto t = copies > 1 ? static_cast<double> (k) / (copies - 1) * 2.0 - 1.0 : 0.0;
                    const auto cents = t * static_cast<double> (patch.unisonDetune) * 0.5;
                    ratio1[static_cast<size_t> (k)] = static_cast<float> (semi1 * std::exp2 ((patch.osc1Fine + cents) / 1200.0));
                    ratio2[static_cast<size_t> (k)] = static_cast<float> (semi2 * std::exp2 ((patch.osc2Fine + cents) / 1200.0));
                    const auto pan = static_cast<float> (t) * patch.unisonSpread;
                    copyL[static_cast<size_t> (k)] = (copies > 1 ? std::cos ((pan + 1.0f) * 0.25f * 3.14159265f) * std::sqrt (2.0f) : 1.0f) * norm;
                    copyR[static_cast<size_t> (k)] = (copies > 1 ? std::sin ((pan + 1.0f) * 0.25f * 3.14159265f) * std::sqrt (2.0f) : 1.0f) * norm;
                }
                lfoActive = patch.lfoGoesTo() != model::synth::LfoTarget::off && patch.lfoDepth > 0.0f;
            }

            void release (Voice& v) noexcept
            {
                v.stage = Stage::release;
                v.releaseAge = v.age;
                v.filterAtRelease = v.envFilter;
            }

            void noteOn (int key, float velocity) noexcept
            {
                Voice* target = nullptr;
                for (auto& v : voices)
                    if (v.stage == Stage::off) { target = &v; break; }
                if (target == nullptr)
                {
                    target = &voices[0];
                    for (auto& v : voices)
                        if (v.age > target->age) target = &v;
                }

                *target = {};
                target->stage = Stage::attack;
                target->key = key;
                target->velocity = velocity;
                target->freq = 440.0f * std::pow (2.0f, (static_cast<float> (key) - 69.0f) / 12.0f);
                target->phase2[0] = 0.25f;
                for (int k = 1; k < maxCopies; ++k)
                {
                    // Copies start at different points of the cycle, so unison never starts as one loud peak.
                    target->phase1[static_cast<size_t> (k)] = std::fmod (0.618034f * static_cast<float> (k), 1.0f);
                    target->phase2[static_cast<size_t> (k)] = std::fmod (0.25f + 0.381966f * static_cast<float> (k), 1.0f);
                }
                target->noise.state ^= static_cast<std::uint32_t> (key) * 2654435761u;
                // Gentle stereo spread by pitch.
                const float pan = juce::jlimit (-0.4f, 0.4f, (static_cast<float> (key) - 60.0f) / 40.0f);
                target->panL = std::cos ((pan + 1.0f) * 0.25f * 3.14159265f);
                target->panR = std::sin ((pan + 1.0f) * 0.25f * 3.14159265f);

                // The note's own pan, fine pitch, mod X/Y and portamento, when the song set them.
                const auto next = pending.take (key);
                float l = 1.0f, r = 1.0f;
                expression::panGains (next.pan, l, r);
                target->panL *= l;
                target->panR *= r;
                target->fine = next.fineSemitones;
                if (next.portaSeconds > 0.0f)
                {
                    target->glide.start (next.portaFrom + next.fineSemitones, next.fineSemitones, next.portaSeconds, sampleRate);
                    target->gliding = true;
                }
                else if (patch.glide > 0.0f && lastKey >= 0 && lastKey != key)
                {
                    target->glide.start (static_cast<float> (lastKey - key) + next.fineSemitones, next.fineSemitones, patch.glide, sampleRate);
                    target->gliding = true;
                }
                else
                    target->glide.semitones = target->glide.target = next.fineSemitones;
                target->pitchRatio = std::exp2 (target->glide.semitones / 12.0f);
                target->cutoffMul = std::exp2 ((next.modX - 0.5f) * 4.0f);      // two octaves each way
                target->resonanceMul = std::exp2 ((next.modY - 0.5f) * 2.0f);   // an octave of Q each way
                lastKey = key;
            }

            void noteOff (int key) noexcept
            {
                for (auto& v : voices)
                    if (v.key == key && v.stage != Stage::off && v.stage != Stage::release)
                    {
                        if (sustainDown)
                            v.sustained = true;   // the pedal holds it
                        else
                            release (v);
                    }
            }

            /** MIDI CC: 1 mod wheel, 7 volume, 10 pan, 11 expression, 64 sustain,
                71 resonance, 74 brightness, 120/123 all off, 121 reset controllers. */
            void controller (int number, int value) noexcept
            {
                const float v = static_cast<float> (value) / 127.0f;
                switch (number)
                {
                    case 1:  modDepth = v; break;
                    case 7:  volume = v; break;
                    case 10: setPan (v); break;
                    case 11: expression = v; break;
                    case 64:
                        sustainDown = value >= 64;
                        if (! sustainDown)
                            for (auto& voice : voices)
                                if (voice.sustained)
                                {
                                    voice.sustained = false;
                                    if (voice.stage != Stage::off)
                                        release (voice);
                                }
                        break;
                    case 71:  resonanceScale = std::pow (2.0f, (v - 0.5f) * 2.0f); break;
                    case 74:  cutoffScale = std::pow (2.0f, (v - 0.5f) * 4.0f); break;
                    case 120: case 123: allNotesOff(); break;
                    case 121: resetControllers(); break;
                    default: break;
                }
            }

            void setBend (int value14) noexcept
            {
                bend = std::pow (2.0f, static_cast<float> (value14 - 8192) / 8192.0f * bendRange / 12.0f);
            }

            void resetControllers() noexcept
            {
                modDepth = 0.0f;
                volume = 100.0f / 127.0f;
                expression = 1.0f;
                cutoffScale = resonanceScale = 1.0f;
                bend = pitch = 1.0f;
                setPan (64.0f / 127.0f);
                if (sustainDown)
                    controller (64, 0);
            }

            void setPan (float v) noexcept
            {
                const float p = juce::jlimit (-1.0f, 1.0f, (v - 64.0f / 127.0f) / (63.0f / 127.0f));
                // Balance: centre leaves both sides at unity.
                panL = p > 0.0f ? 1.0f - p : 1.0f;
                panR = p < 0.0f ? 1.0f + p : 1.0f;
            }

            /** Volume (CC 7) is relative to its default of 100, so a song without it sounds as before. */
            [[nodiscard]] float targetGain() const noexcept
            {
                const float vol = volume / (100.0f / 127.0f);
                return vol * vol * expression * expression * patch.level;
            }

            /** The filter envelope at the voice's age: a linear attack, then an exponential fall to the
                sustain level; after the note ends, an exponential fall from wherever it was. */
            float filterEnvelope (const Voice& v) const noexcept
            {
                if (v.releaseAge >= 0.0f)
                    return v.filterAtRelease * std::exp (-(v.age - v.releaseAge) / std::max (patch.filterRelease, 0.001f));
                if (patch.filterAttack > 0.0f && v.age < patch.filterAttack)
                    return v.age / patch.filterAttack;
                const auto s = patch.filterSustain;
                return s + (1.0f - s) * std::exp (-(v.age - patch.filterAttack) / std::max (patch.filterDecay, 0.001f));
            }

            void renderVoice (Voice& v, float& outL, float& outR) noexcept
            {
                const float dt = 1.0f / sampleRate;
                switch (v.stage)
                {
                    case Stage::attack:
                        v.level += dt / std::max (patch.attack, 0.001f);
                        if (v.level >= 1.0f) { v.level = 1.0f; v.stage = Stage::decay; }
                        break;
                    case Stage::decay:
                        v.level -= dt / std::max (patch.decay, 0.001f) * (1.0f - patch.sustain);
                        if (v.level <= patch.sustain) { v.level = patch.sustain; v.stage = Stage::sustain; }
                        break;
                    case Stage::sustain: break;
                    case Stage::release:
                        v.level -= dt / std::max (patch.release, 0.001f);
                        if (v.level <= 0.0f) { v.level = 0.0f; v.stage = Stage::off; return; }
                        break;
                    case Stage::off: return;
                }

                v.age += dt;
                v.envFilter = filterEnvelope (v);

                if (v.gliding)
                {
                    v.gliding = v.glide.advance();
                    v.pitchRatio = std::exp2 (v.glide.semitones / 12.0f);
                }
                const float freq = v.freq * pitch * v.pitchRatio * lfoPitch;
                const auto w1 = patch.wave1(), w2 = patch.wave2();
                float oscL = 0.0f, oscR = 0.0f;
                for (int k = 0; k < copies; ++k)
                {
                    const auto i = static_cast<size_t> (k);
                    const float a = oscillator (w1, v.phase1[i], freq * ratio1[i] * dt, v.noise) * patch.osc1Level;
                    const float b = oscillator (w2, v.phase2[i], freq * ratio2[i] * dt, v.noise) * patch.osc2Level;
                    oscL += (a + b) * copyL[i];
                    oscR += (a + b) * copyR[i];
                }

                v.phaseSub += freq * 0.5f * dt;
                if (v.phaseSub >= 1.0f) v.phaseSub -= 1.0f;
                float shared = std::sin (v.phaseSub * twoPi) * patch.subLevel;
                if (patch.noiseLevel > 0.0f)
                    shared += v.noise.next() * patch.noiseLevel;
                oscL += shared;
                oscR += shared;

                if (++filterCounter >= 16)  // update coefficients at a control rate
                    filterCounter = 0;
                if (filterCounter == 0 || v.age <= dt)
                {
                    const auto amount = patch.envAmount * v.envFilter * (1.0f - patch.velocityToFilter + patch.velocityToFilter * v.velocity);
                    auto cutoff = (patch.cutoff + amount) * cutoffScale * v.cutoffMul * lfoCutoff;
                    if (patch.keyTrack > 0.0f)
                        cutoff *= std::pow (freq / 261.63f, patch.keyTrack);
                    const auto q = patch.resonance * resonanceScale * v.resonanceMul;
                    v.filterL.set (cutoff, q, sampleRate);
                    v.filterR.set (cutoff, q, sampleRate);
                }

                const auto amp = v.level * v.velocity * 0.35f * lfoVolume;
                outL = filtered (v.filterL, oscL) * amp;
                outR = filtered (v.filterR, oscR) * amp;
            }

            float filtered (Svf& f, float x) const noexcept
            {
                float band = 0.0f, high = 0.0f;
                const auto low = f.process (x, &band, &high);
                switch (patch.filter())
                {
                    case model::synth::FilterMode::lowPass:  return low;
                    case model::synth::FilterMode::highPass: return high;
                    case model::synth::FilterMode::bandPass: return band;
                }
                return low;
            }

            model::synth::Patch patch {};
            int copies = 1;
            std::array<float, maxCopies> ratio1 {}, ratio2 {}, copyL {}, copyR {};
            bool lfoActive = false;
            float patchLfoPhase = 0.0f, lfoPitch = 1.0f, lfoCutoff = 1.0f, lfoVolume = 1.0f;
            int lastKey = -1;
            float sampleRate = 48000.0f;

            // A new patch from the editor, handed over without blocking the audio thread.
            std::mutex incomingLock;
            model::synth::Patch incoming {};
            std::atomic<bool> patchWaiting { false };

            // Controllers (audio thread)
            static constexpr float bendRange = 2.0f;   // semitones each way
            float bend = 1.0f, pitch = 1.0f, modDepth = 0.0f, lfoPhase = 0.0f;
            float volume = 100.0f / 127.0f, expression = 1.0f, gain = 1.0f;
            float panL = 1.0f, panR = 1.0f;
            float cutoffScale = 1.0f, resonanceScale = 1.0f;
            bool sustainDown = false;
            std::array<Voice, 16> voices {};
            int filterCounter = 0;
            expression::Pending pending;
        };

        /** Modeled Plucked Strings wrapper around pure C++20 ms::dsp::plucked::PluckedStringSynth (F14, ADR-0165). */
        class PluckedInstrument final : public BuiltInInstrument
        {
        public:
            explicit PluckedInstrument (const model::PluckedSettings& s)
            {
                setPluckedSettings (s);
            }

            void prepare (double sr) override
            {
                synth.prepare (sr);
            }

            void setPluckedSettings (const model::PluckedSettings& s) override
            {
                synth.setParams ({ s.excitationPosition, s.damping, s.velocityResponse,
                                   s.tuningCents, s.release, s.bodyResonance });
            }

            void allNotesOff() noexcept override
            {
                synth.allSoundOff();
            }

            void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                int cursor = 0;
                for (const auto meta : events)
                {
                    const int pos = std::clamp (meta.samplePosition, 0, numSamples);
                    if (pos > cursor)
                    {
                        synth.render (left + cursor, right + cursor, pos - cursor);
                        cursor = pos;
                    }
                    const auto msg = meta.getMessage();
                    if (msg.isNoteOn())
                    {
                        if (msg.getVelocity() == 0)
                            synth.noteOff (msg.getNoteNumber());
                        else
                            synth.noteOn (msg.getNoteNumber(), msg.getFloatVelocity());
                    }
                    else if (msg.isNoteOff())
                    {
                        synth.noteOff (msg.getNoteNumber());
                    }
                    else if (msg.isSustainPedalOn())
                    {
                        synth.setSustainPedal (true);
                    }
                    else if (msg.isSustainPedalOff())
                    {
                        synth.setSustainPedal (false);
                    }
                    else if (msg.isPitchWheel())
                    {
                        const float norm = (static_cast<float> (msg.getPitchWheelValue()) - 8192.0f) / 8192.0f;
                        synth.setPitchBendSemitones (norm * 2.0f);
                    }
                    else if (msg.isAllSoundOff())
                    {
                        synth.allSoundOff();
                    }
                    else if (msg.isAllNotesOff())
                    {
                        synth.allNotesOff();
                    }
                }
                if (cursor < numSamples)
                    synth.render (left + cursor, right + cursor, numSamples - cursor);
            }

        private:
            dsp::plucked::PluckedStringSynth synth;
        };

        /** Unified Mr Instrument wrapper around pure C++20 ms::dsp::mrinstruments::MrInstrumentEngine (ADR-0207). */
        class MrInstrumentRuntime final : public BuiltInInstrument
        {
        public:
            explicit MrInstrumentRuntime (const model::instruments::MrInstrumentState& s)
            {
                setMrInstrumentState (s);
            }

            void prepare (double sr) override
            {
                engine.prepare (sr);
            }

            void setMrInstrumentState (const model::instruments::MrInstrumentState& s) override
            {
                dsp::mrinstruments::EngineParams p;
                const auto* def = model::instruments::findLeadByFamily (s.familyId);
                if (def != nullptr)
                {
                    p.engine = static_cast<dsp::mrinstruments::EngineType> (
                        std::clamp (static_cast<int> (def->renderer), 0, static_cast<int> (dsp::mrinstruments::EngineType::percussion)));
                    p.family = static_cast<dsp::mrinstruments::FamilyArchetype> (static_cast<int> (def->editor));
                    p.voiceCap = def->ecoVoices;
                }
                p.quality = static_cast<int> (s.quality);
                p.active = s.active;
                p.missingDefinition = s.missingDefinition || (def == nullptr);
                p.macros = s.macros;
                p.transposeSemitones = s.transposeSemitones;
                p.tuneCents = s.tuneCents;
                p.ampAttack = s.ampAttack; p.ampHold = s.ampHold; p.ampDecay = s.ampDecay;
                p.ampSustain = s.ampSustain; p.ampRelease = s.ampRelease;
                p.fltAttack = s.fltAttack; p.fltHold = s.fltHold; p.fltDecay = s.fltDecay;
                p.fltSustain = s.fltSustain; p.fltRelease = s.fltRelease;
                p.voiceCutoffHz = s.voiceCutoffHz;
                p.voiceResonance = s.voiceResonance;
                p.voiceEnvAmount = s.voiceEnvAmount;
                p.postFilterOn = s.postFilterOn;
                p.postFilterMode = static_cast<int> (s.postFilter);
                p.postFilterCutoffHz = s.postFilterCutoffHz;
                p.postFilterRes = s.postFilterRes;
                p.postFilterGainDb = s.postFilterGainDb;
                p.echoOn = s.echoOn;
                p.echoMode = static_cast<int> (s.echoMode);
                p.echoTimeMs = s.echoTimeMs;
                p.echoFeedback = s.echoFeedback;
                p.echoMix = s.echoMix;
                p.echoDamping = s.echoDamping;
                p.echoMod = s.echoMod;
                p.spaceOn = s.spaceOn;
                p.spaceDecay = s.spaceDecay;
                p.spaceSize = s.spaceSize;
                p.spaceMix = s.spaceMix;
                p.spaceDamping = s.spaceDamping;
                p.spaceModDepth = s.spaceModDepth;
                p.spaceModRate = s.spaceModRate;
                p.dynamicsOn = s.dynamicsOn;
                p.dynamicsMode = static_cast<int> (s.dynamicsMode);
                p.dynamicsDrive = s.dynamicsDrive;
                p.dynamicsMix = s.dynamicsMix;
                p.outputTrimDb = s.outputTrimDb;
                p.seed = s.seed;
                engine.setParams (p);
            }

            void setMrInstrumentTelemetryEnabled (bool enabled) noexcept override
            {
                engine.setTelemetryEnabled (enabled);
            }

            dsp::mrinstruments::Telemetry mrInstrumentTelemetry() const noexcept override
            {
                return engine.readTelemetry();
            }

            void allNotesOff() noexcept override
            {
                engine.allNotesOff();
            }

            void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override
            {
                if (left == nullptr || right == nullptr || numSamples <= 0)
                    return;

                int cursor = 0;
                for (const auto meta : events)
                {
                    const int pos = std::clamp (meta.samplePosition, 0, numSamples);
                    if (pos > cursor)
                    {
                        engine.render (left + cursor, right + cursor, pos - cursor);
                        cursor = pos;
                    }
                    const auto msg = meta.getMessage();
                    if (msg.isNoteOn())
                    {
                        if (msg.getVelocity() == 0)
                            engine.noteOff (msg.getNoteNumber());
                        else
                            engine.noteOn (msg.getNoteNumber(), msg.getFloatVelocity());
                    }
                    else if (msg.isNoteOff())
                        engine.noteOff (msg.getNoteNumber());
                    else if (msg.isSustainPedalOn())
                        engine.setSustainPedal (true);
                    else if (msg.isSustainPedalOff())
                        engine.setSustainPedal (false);
                    else if (msg.isPitchWheel())
                        engine.setPitchBendSemitones (((static_cast<float> (msg.getPitchWheelValue()) - 8192.0f) / 8192.0f) * 2.0f);
                    else if (msg.isChannelPressure())
                        engine.setChannelPressure (static_cast<float> (msg.getChannelPressureValue()) / 127.0f);
                    else if (msg.isAllSoundOff())
                        engine.panic();
                    else if (msg.isAllNotesOff())
                        engine.allNotesOff();
                }
                if (cursor < numSamples)
                    engine.render (left + cursor, right + cursor, numSamples - cursor);
            }

        private:
            dsp::mrinstruments::MrInstrumentEngine engine;
        };
    }

    std::unique_ptr<BuiltInInstrument> createStudioSynth (const model::synth::Patch& patch)
    {
        return std::make_unique<StudioSynth> (patch);
    }

    std::unique_ptr<BuiltInInstrument> createPluckedInstrument (const model::PluckedSettings& s)
    {
        return std::make_unique<PluckedInstrument> (s);
    }

    std::unique_ptr<BuiltInInstrument> createMrInstrument (const model::instruments::MrInstrumentState& s)
    {
        return std::make_unique<MrInstrumentRuntime> (s);
    }

    std::unique_ptr<BuiltInInstrument> createBuiltInInstrument (model::InstrumentKind kind, const std::string& preset)
    {
        if (kind == model::InstrumentKind::synth)
            return std::make_unique<StudioSynth> (model::synth::presetPatch (preset));
        if (kind == model::InstrumentKind::plucked)
        {
            const auto p = dsp::plucked::presetParams (preset);
            return std::make_unique<PluckedInstrument> (model::PluckedSettings {
                p.excitationPosition, p.damping, p.velocityResponse, p.tuningCents, p.release, p.bodyResonance });
        }
        if (kind == model::InstrumentKind::mrInstrument)
            return std::make_unique<MrInstrumentRuntime> (model::instruments::defaultStateForFamily (preset));
        if (kind == model::InstrumentKind::plugin || kind == model::InstrumentKind::soundfont || kind == model::InstrumentKind::sampler)
            return nullptr;   // hosted plugins, SoundFonts and samplers are created by the player
        return std::make_unique<DrumInstrument> (kind, preset);
    }
}
