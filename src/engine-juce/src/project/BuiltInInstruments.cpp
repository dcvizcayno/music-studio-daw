#include "BuiltInInstruments.h"
#include "NoteExpression.h"

#include <cmath>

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
            explicit DrumInstrument (model::InstrumentKind k) : kind (k) {}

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
                float t = 0.0f, phase = 0.0f, velocity = 1.0f;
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
                    case model::InstrumentKind::snare:   target->filterA.set (1800.0f, 0.7f, sampleRate); break;
                    case model::InstrumentKind::hat:
                    case model::InstrumentKind::openHat: target->filterA.set (7500.0f, 0.8f, sampleRate);
                                                         target->filterB.set (11000.0f, 0.7f, sampleRate); break;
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
                        const float freq = 48.0f + 120.0f * std::exp (-t * 32.0f);
                        v.phase += twoPi * freq * dt;
                        const float body = std::sin (v.phase) * std::exp (-t * 6.5f);
                        const float click = noise.next() * std::exp (-t * 400.0f) * 0.3f;
                        s = std::tanh ((body + click) * 1.6f) * 0.9f;
                        decayEnd = 0.9f;
                        break;
                    }
                    case model::InstrumentKind::snare:
                    {
                        v.phase += twoPi * 190.0f * dt;
                        float band = 0.0f, high = 0.0f;
                        v.filterA.process (noise.next(), &band, &high);
                        s = std::sin (v.phase) * std::exp (-t * 22.0f) * 0.45f
                          + (high * 0.6f + band * 0.5f) * std::exp (-t * 13.0f) * 0.9f;
                        decayEnd = 0.5f;
                        break;
                    }
                    case model::InstrumentKind::hat:
                    case model::InstrumentKind::openHat:
                    {
                        float high = 0.0f;
                        v.filterA.process (noise.next(), nullptr, &high);
                        float high2 = 0.0f;
                        v.filterB.process (high, nullptr, &high2);
                        const float rate = kind == model::InstrumentKind::hat ? 38.0f : 6.0f;
                        s = (high * 0.7f + high2 * 0.5f) * std::exp (-t * rate) * 0.55f;
                        decayEnd = kind == model::InstrumentKind::hat ? 0.25f : 1.0f;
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
                        const float freq = 95.0f + 60.0f * std::exp (-t * 18.0f);
                        v.phase += twoPi * freq * dt;
                        s = std::sin (v.phase) * std::exp (-t * 9.0f) * 0.8f;
                        decayEnd = 0.7f;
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
            float sampleRate = 48000.0f;
            std::array<Voice, 6> voices {};
            NoiseSource noise;
        };

        //==============================================================================
        class PolySynth final : public BuiltInInstrument
        {
        public:
            explicit PolySynth (const std::string& presetName)
            {
                if (presetName == "bass")      preset = { 0.003f, 0.25f, 0.65f, 0.08f, 0.15f, 0.55f, 420.0f, 900.0f, 0.9f, 0.0f };
                else if (presetName == "lead") preset = { 0.005f, 0.2f, 0.7f, 0.15f, 0.9f, 0.0f, 1800.0f, 2500.0f, 1.2f, 0.008f };
                else if (presetName == "pad")  preset = { 0.6f, 1.0f, 0.8f, 1.2f, 0.7f, 0.0f, 900.0f, 500.0f, 0.7f, 0.012f };
                else /* keys */                preset = { 0.008f, 0.6f, 0.45f, 0.35f, 0.55f, 0.0f, 1400.0f, 2200.0f, 0.75f, 0.006f };
            }

            void prepare (double sr) override
            {
                sampleRate = static_cast<float> (sr);
                allNotesOff();
                for (auto& v : voices)
                    v = {};
                resetControllers();
                gain = targetGain();
                pending.clear();
            }

            void allNotesOff() noexcept override
            {
                for (auto& v : voices)
                {
                    v.sustained = false;
                    if (v.stage != Stage::off)
                        v.stage = Stage::release;
                }
            }

            void render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept override
            {
                auto it = events.begin();
                for (int i = 0; i < numSamples; ++i)
                {
                    while (it != events.end() && (*it).samplePosition <= i)
                    {
                        const auto* d = (*it).data;
                        if (expression::Message m; expression::decode (d, (*it).numBytes, m))
                        {
                            // Per-note properties and glides from the player (ADR-0067).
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

                    float l = 0.0f, r = 0.0f;
                    for (auto& v : voices)
                        if (v.stage != Stage::off)
                        {
                            const float s = renderVoice (v);
                            l += s * v.panL;
                            r += s * v.panR;
                        }

                    left[i] += l * gain * panL;
                    right[i] += r * gain * panR;
                }
            }

        private:
            enum class Stage { off, attack, decay, sustain, release };

            struct Preset
            {
                float attack, decay, sustain, release;
                float sawMix, subMix;
                float cutoff, envAmount, resonance, detune;
            };

            struct Voice
            {
                Stage stage = Stage::off;
                int key = -1;
                float level = 0.0f, velocity = 0.0f, freq = 440.0f;
                float phaseA = 0.0f, phaseB = 0.25f, phaseSub = 0.0f;
                float envFilter = 0.0f, age = 0.0f;
                bool sustained = false;   // released while the sustain pedal was down
                float panL = 0.707f, panR = 0.707f;
                Svf filter;
                // Per-note properties (ADR-0067)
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

            static float saw (float& phase, float inc) noexcept
            {
                float v = 2.0f * phase - 1.0f - polyBlep (phase, inc);
                phase += inc;
                if (phase >= 1.0f) phase -= 1.0f;
                return v;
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
                else
                    target->glide.semitones = target->glide.target = next.fineSemitones;
                target->pitchRatio = std::exp2 (target->glide.semitones / 12.0f);
                target->cutoffMul = std::exp2 ((next.modX - 0.5f) * 4.0f);      // two octaves each way
                target->resonanceMul = std::exp2 ((next.modY - 0.5f) * 2.0f);   // an octave of Q each way
            }

            void noteOff (int key) noexcept
            {
                for (auto& v : voices)
                    if (v.key == key && v.stage != Stage::off && v.stage != Stage::release)
                    {
                        if (sustainDown)
                            v.sustained = true;   // the pedal holds it
                        else
                            v.stage = Stage::release;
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
                                        voice.stage = Stage::release;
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
                return vol * vol * expression * expression;
            }

            float renderVoice (Voice& v) noexcept
            {
                const float dt = 1.0f / sampleRate;
                switch (v.stage)
                {
                    case Stage::attack:
                        v.level += dt / std::max (preset.attack, 0.001f);
                        if (v.level >= 1.0f) { v.level = 1.0f; v.stage = Stage::decay; }
                        break;
                    case Stage::decay:
                        v.level -= dt / std::max (preset.decay, 0.001f) * (1.0f - preset.sustain);
                        if (v.level <= preset.sustain) { v.level = preset.sustain; v.stage = Stage::sustain; }
                        break;
                    case Stage::sustain: break;
                    case Stage::release:
                        v.level -= dt / std::max (preset.release, 0.001f);
                        if (v.level <= 0.0f) { v.level = 0.0f; v.stage = Stage::off; return 0.0f; }
                        break;
                    case Stage::off: return 0.0f;
                }

                v.age += dt;
                v.envFilter = std::exp (-v.age * 6.0f);

                if (v.gliding)
                {
                    v.gliding = v.glide.advance();
                    v.pitchRatio = std::exp2 (v.glide.semitones / 12.0f);
                }
                const float freq = v.freq * pitch * v.pitchRatio;
                const float incA = freq * (1.0f + preset.detune) * dt;
                const float incB = freq * (1.0f - preset.detune) * dt;
                float osc = (saw (v.phaseA, incA) + saw (v.phaseB, incB)) * 0.5f * preset.sawMix;

                v.phaseSub += freq * 0.5f * dt;
                if (v.phaseSub >= 1.0f) v.phaseSub -= 1.0f;
                osc += std::sin (v.phaseSub * twoPi) * preset.subMix;

                if (++filterCounter >= 16)  // update coefficients at a control rate
                    filterCounter = 0;
                if (filterCounter == 0 || v.age <= dt)
                    v.filter.set ((preset.cutoff + preset.envAmount * v.envFilter * v.velocity) * cutoffScale * v.cutoffMul,
                                  preset.resonance * resonanceScale * v.resonanceMul, sampleRate);

                return v.filter.process (osc) * v.level * v.velocity * 0.35f;
            }

            Preset preset {};
            float sampleRate = 48000.0f;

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
    }

    std::unique_ptr<BuiltInInstrument> createBuiltInInstrument (model::InstrumentKind kind, const std::string& preset)
    {
        if (kind == model::InstrumentKind::synth)
            return std::make_unique<PolySynth> (preset);
        if (kind == model::InstrumentKind::plugin || kind == model::InstrumentKind::soundfont || kind == model::InstrumentKind::sampler)
            return nullptr;   // hosted plugins, SoundFonts and samplers are created by the player
        return std::make_unique<DrumInstrument> (kind);
    }
}
