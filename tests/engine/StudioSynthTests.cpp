#include "../../src/engine-juce/src/project/BuiltInInstruments.h"

#include <ms/model/Synth.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace ms;

namespace
{
    constexpr double rate = 48000.0;

    // The synth exactly as it was before the Studio Synth (ADR-0081): two detuned saws, a sub, a
    // low-pass state variable filter opened by exp(-6 t), a linear volume envelope. Kept here to
    // prove the four original presets still render the same samples.
    namespace legacy
    {
        constexpr float twoPi = 6.28318530718f;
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
            float process (float x) noexcept
            {
                const float v3 = x - ic2;
                const float v1 = a1 * ic1 + a2 * v3;
                const float v2 = ic2 + a2 * ic1 + a3 * v3;
                ic1 = 2.0f * v1 - ic1;
                ic2 = 2.0f * v2 - ic2;
                return v2;
            }
        };
        struct Preset { float attack, decay, sustain, release, sawMix, subMix, cutoff, envAmount, resonance, detune; };
        Preset preset (const std::string& n)
        {
            if (n == "bass") return { 0.003f, 0.25f, 0.65f, 0.08f, 0.15f, 0.55f, 420.0f, 900.0f, 0.9f, 0.0f };
            if (n == "lead") return { 0.005f, 0.2f, 0.7f, 0.15f, 0.9f, 0.0f, 1800.0f, 2500.0f, 1.2f, 0.008f };
            if (n == "pad")  return { 0.6f, 1.0f, 0.8f, 1.2f, 0.7f, 0.0f, 900.0f, 500.0f, 0.7f, 0.012f };
            return { 0.008f, 0.6f, 0.45f, 0.35f, 0.55f, 0.0f, 1400.0f, 2200.0f, 0.75f, 0.006f };
        }
        float polyBlep (float t, float dt)
        {
            if (t < dt)        { t /= dt; return t + t - t * t - 1.0f; }
            if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
            return 0.0f;
        }
        float saw (float& phase, float inc)
        {
            float v = 2.0f * phase - 1.0f - polyBlep (phase, inc);
            phase += inc;
            if (phase >= 1.0f) phase -= 1.0f;
            return v;
        }
        enum class Stage { off, attack, decay, sustain, release };
        struct Voice
        {
            Stage stage = Stage::off;
            int key = -1;
            float level = 0, velocity = 0, freq = 440, phaseA = 0, phaseB = 0.25f, phaseSub = 0, envFilter = 0, age = 0;
            float panL = 0.707f, panR = 0.707f;
            Svf filter;
        };
        struct Synth
        {
            Preset p;
            std::array<Voice, 16> voices {};
            int filterCounter = 0;
            float sr = static_cast<float> (rate);

            void noteOn (int key, float velocity)
            {
                Voice* t = nullptr;
                for (auto& v : voices) if (v.stage == Stage::off) { t = &v; break; }
                *t = {};
                t->stage = Stage::attack; t->key = key; t->velocity = velocity;
                t->freq = 440.0f * std::pow (2.0f, (static_cast<float> (key) - 69.0f) / 12.0f);
                const float pan = std::clamp ((static_cast<float> (key) - 60.0f) / 40.0f, -0.4f, 0.4f);
                t->panL = std::cos ((pan + 1.0f) * 0.25f * 3.14159265f);
                t->panR = std::sin ((pan + 1.0f) * 0.25f * 3.14159265f);
            }
            void noteOff (int key)
            {
                for (auto& v : voices)
                    if (v.key == key && v.stage != Stage::off && v.stage != Stage::release)
                        v.stage = Stage::release;
            }
            float voice (Voice& v)
            {
                const float dt = 1.0f / sr;
                switch (v.stage)
                {
                    case Stage::attack: v.level += dt / std::max (p.attack, 0.001f); if (v.level >= 1.0f) { v.level = 1.0f; v.stage = Stage::decay; } break;
                    case Stage::decay: v.level -= dt / std::max (p.decay, 0.001f) * (1.0f - p.sustain); if (v.level <= p.sustain) { v.level = p.sustain; v.stage = Stage::sustain; } break;
                    case Stage::sustain: break;
                    case Stage::release: v.level -= dt / std::max (p.release, 0.001f); if (v.level <= 0.0f) { v.level = 0.0f; v.stage = Stage::off; return 0.0f; } break;
                    case Stage::off: return 0.0f;
                }
                v.age += dt;
                v.envFilter = std::exp (-v.age * 6.0f);
                const float freq = v.freq;
                float osc = (saw (v.phaseA, freq * (1.0f + p.detune) * dt) + saw (v.phaseB, freq * (1.0f - p.detune) * dt)) * 0.5f * p.sawMix;
                v.phaseSub += freq * 0.5f * dt;
                if (v.phaseSub >= 1.0f) v.phaseSub -= 1.0f;
                osc += std::sin (v.phaseSub * twoPi) * p.subMix;
                if (++filterCounter >= 16) filterCounter = 0;
                if (filterCounter == 0 || v.age <= dt)
                    v.filter.set (p.cutoff + p.envAmount * v.envFilter * v.velocity, p.resonance, sr);
                return v.filter.process (osc) * v.level * v.velocity * 0.35f;
            }
            void render (std::vector<float>& l, std::vector<float>& r, int from, int to)
            {
                for (int i = from; i < to; ++i)
                {
                    float a = 0, b = 0;
                    for (auto& v : voices)
                        if (v.stage != Stage::off) { const auto s = voice (v); a += s * v.panL; b += s * v.panR; }
                    l[static_cast<size_t> (i)] += a;
                    r[static_cast<size_t> (i)] += b;
                }
            }
        };
    }

    struct Rendered { std::vector<float> l, r; };

    /** Three notes: a chord held for a second, released, then 1.5 seconds of tail. */
    Rendered renderNew (engine::BuiltInInstrument& synth, int seconds = 3)
    {
        synth.prepare (rate);
        const auto n = static_cast<int> (rate) * seconds;
        Rendered out { std::vector<float> (static_cast<size_t> (n)), std::vector<float> (static_cast<size_t> (n)) };
        constexpr int block = 480;
        for (int start = 0; start < n; start += block)
        {
            juce::MidiBuffer events;
            if (start == 0)
                for (const int key : { 48, 60, 67 })
                    events.addEvent (juce::MidiMessage::noteOn (1, key, static_cast<juce::uint8> (100)), 0);
            if (start == static_cast<int> (rate))
                for (const int key : { 48, 60, 67 })
                    events.addEvent (juce::MidiMessage::noteOff (1, key), 0);
            synth.render (out.l.data() + start, out.r.data() + start, std::min (block, n - start), events);
        }
        return out;
    }

    Rendered renderLegacy (const std::string& preset, int seconds = 3)
    {
        legacy::Synth synth;
        synth.p = legacy::preset (preset);
        const auto n = static_cast<int> (rate) * seconds;
        Rendered out { std::vector<float> (static_cast<size_t> (n)), std::vector<float> (static_cast<size_t> (n)) };
        for (const int key : { 48, 60, 67 })
            synth.noteOn (key, 100.0f / 127.0f);
        synth.render (out.l, out.r, 0, static_cast<int> (rate));
        for (const int key : { 48, 60, 67 })
            synth.noteOff (key);
        synth.render (out.l, out.r, static_cast<int> (rate), n);
        return out;
    }

    float peak (const std::vector<float>& x) { float p = 0; for (auto v : x) p = std::max (p, std::abs (v)); return p; }
    float maxDiff (const std::vector<float>& a, const std::vector<float>& b)
    {
        float d = 0;
        for (size_t i = 0; i < a.size(); ++i) d = std::max (d, std::abs (a[i] - b[i]));
        return d;
    }
}

TEST_CASE ("Studio Synth: the four original presets render what the original synth rendered", "[synth]")
{
    for (const char* name : { "bass", "keys", "lead", "pad" })
    {
        INFO (name);
        auto synth = engine::createBuiltInInstrument (model::InstrumentKind::synth, name);
        const auto now = renderNew (*synth);
        const auto before = renderLegacy (name);
        REQUIRE (peak (before.l) > 0.05f);
        // Within float rounding: more than 90 dB below the signal.
        CHECK (maxDiff (now.l, before.l) < peak (before.l) * 3.0e-5f);
        CHECK (maxDiff (now.r, before.r) < peak (before.r) * 3.0e-5f);
    }
}

TEST_CASE ("Studio Synth: unison, waves, the LFO and a new patch while playing", "[synth]")
{
    auto patch = model::synth::presetPatch ("keys");
    patch.unison = 5.0f;
    patch.unisonDetune = 25.0f;
    patch.unisonSpread = 1.0f;
    auto wide = engine::createStudioSynth (patch);
    const auto w = renderNew (*wide);
    CHECK (maxDiff (w.l, w.r) > 0.01f);              // copies spread across the stereo field
    CHECK (peak (w.l) < 1.0f);

    auto tremolo = model::synth::presetPatch ("pad");
    tremolo.lfoTarget = static_cast<float> (model::synth::LfoTarget::volume);
    tremolo.lfoDepth = 1.0f;
    tremolo.lfoRate = 4.0f;
    auto t = engine::createStudioSynth (tremolo);
    const auto tr = renderNew (*t);
    // During the held chord, 50 ms windows swing between loud and nearly silent.
    float lo = 1.0f, hi = 0.0f;
    for (int w0 = static_cast<int> (rate * 0.7); w0 < static_cast<int> (rate * 0.95); w0 += 2400)
    {
        float e = 0.0f;
        for (int i = w0; i < w0 + 2400; ++i) e = std::max (e, std::abs (tr.l[static_cast<size_t> (i)]));
        lo = std::min (lo, e); hi = std::max (hi, e);
    }
    CHECK (hi > lo * 4.0f);

    for (const auto wave : { model::synth::Wave::square, model::synth::Wave::triangle, model::synth::Wave::sine, model::synth::Wave::noise })
    {
        auto p = model::synth::presetPatch ("lead");
        p.osc1Wave = p.osc2Wave = static_cast<float> (wave);
        auto s = engine::createStudioSynth (p);
        const auto out = renderNew (*s, 2);
        CHECK (peak (out.l) > 0.01f);
        CHECK (std::all_of (out.l.begin(), out.l.end(), [] (float v) { return std::isfinite (v); }));
    }

    // A new patch reaches a playing synth at the next block.
    auto synth = engine::createStudioSynth (model::synth::presetPatch ("keys"));
    synth->prepare (rate);
    std::vector<float> l (4800), r (4800);
    juce::MidiBuffer on;
    on.addEvent (juce::MidiMessage::noteOn (1, 60, static_cast<juce::uint8> (100)), 0);
    synth->render (l.data(), r.data(), 2400, on);
    auto quiet = model::synth::presetPatch ("keys");
    quiet.level = 0.0f;
    synth->setSynthPatch (quiet);
    synth->render (l.data() + 2400, r.data() + 2400, 2400, {});
    float tail = 0.0f;
    for (size_t i = 4000; i < 4800; ++i) tail = std::max (tail, std::abs (l[i]));
    CHECK (tail < 0.01f);   // the level glides to silence
}

TEST_CASE ("F14 Modeled Plucked Strings engine integration: MIDI chords, live updates and MIDI panic", "[engine][plucked][f14]")
{
    model::PluckedSettings s;
    s.excitationPosition = 0.20f;
    s.damping = 0.24f;
    s.velocityResponse = 0.75f;
    s.tuningCents = 0.0f;
    s.release = 0.14f;
    s.bodyResonance = 0.40f;

    auto inst = engine::createPluckedInstrument (s);
    REQUIRE (inst != nullptr);
    inst->prepare (rate);

    std::vector<float> l (14400, 0.0f), r (14400, 0.0f);
    juce::MidiBuffer chord;
    chord.addEvent (juce::MidiMessage::noteOn (1, 40, static_cast<juce::uint8> (105)), 0);
    chord.addEvent (juce::MidiMessage::noteOn (1, 47, static_cast<juce::uint8> (100)), 480);
    chord.addEvent (juce::MidiMessage::noteOn (1, 52, static_cast<juce::uint8> (98)), 960);
    chord.addEvent (juce::MidiMessage::noteOn (1, 56, static_cast<juce::uint8> (96)), 1440);
    inst->render (l.data(), r.data(), 4800, chord);
    CHECK (peak (l) > 0.08f);

    // Live settings update mid-note keeps audio finite and uninterrupted.
    s.damping = 0.45f;
    inst->setPluckedSettings (s);
    inst->render (l.data() + 4800, r.data() + 4800, 4800, {});

    // MIDI panic (CC 120 All Sound Off) silences cleanly within 20 ms.
    juce::MidiBuffer panic;
    panic.addEvent (juce::MidiMessage::allSoundOff (1), 0);
    inst->render (l.data() + 9600, r.data() + 9600, 4800, panic);
    float tail = 0.0f;
    for (size_t i = 12000; i < 14400; ++i)
    {
        REQUIRE (std::isfinite (l[i]));
        tail = std::max (tail, std::abs (l[i]));
    }
    CHECK (tail < 1.0e-4f);
}
