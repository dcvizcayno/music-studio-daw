#include "SamplerInstrument.h"

#include <algorithm>
#include <cmath>

namespace ms::engine
{
    namespace
    {
        constexpr float cutSeconds = 0.004f;   // how fast a cut group or CC 120 silences a voice (no click)
    }

    SamplerInstrument::SamplerInstrument (std::shared_ptr<const AudioAsset> sample, const model::SamplerSettings& s)
        : asset (std::move (sample)), settings (s)
    {
    }

    void SamplerInstrument::prepare (double sr)
    {
        sampleRate = static_cast<float> (sr > 0.0 ? sr : 48000.0);
        allNotesOff();
        bend = 1.0f;
        volume = expression = 1.0f;
        sustainDown = false;
    }

    void SamplerInstrument::allNotesOff() noexcept
    {
        for (auto& v : voices)
            v = {};
        pending.clear();
    }

    void SamplerInstrument::startRelease (Voice& v, float seconds) noexcept
    {
        v.stage = Stage::release;
        v.held = false;
        const auto samples = std::max (1.0f, seconds * sampleRate);
        v.releaseStep = std::max (v.level, 1.0e-4f) / samples;
    }

    void SamplerInstrument::cutAll (float seconds) noexcept
    {
        for (auto& v : voices)
            if (v.stage != Stage::off)
                startRelease (v, seconds);
    }

    void SamplerInstrument::noteOn (int key, float velocity) noexcept
    {
        if (! hasSample())
            return;
        if (settings.cutGroup > 0)
            cutAll (cutSeconds);   // a cut group also cuts itself: one sound of the group at a time

        // A free voice, else the oldest one.
        Voice* target = &voices[0];
        for (auto& v : voices)
        {
            if (v.stage == Stage::off) { target = &v; break; }
            if (v.age < target->age) target = &v;
        }

        auto& v = *target;
        v = {};
        v.key = key;
        v.age = ++counter;
        v.gain = velocity * velocity;   // velocity to level, as the other built-in instruments
        const auto semitones = static_cast<double> (key - settings.rootKey) + static_cast<double> (settings.pitch);
        v.rate = asset->sampleRate / static_cast<double> (sampleRate) * std::pow (2.0, semitones / 12.0);
        v.position = settings.reverse ? static_cast<double> (asset->buffer.getNumSamples() - 2) : 0.0;
        const auto next = pending.take (key);
        v.fine = next.fineSemitones;
        expression::panGains (next.pan, v.panL, v.panR);
        if (next.portaSeconds > 0.0f)
            v.glide.start (next.portaFrom + next.fineSemitones, next.fineSemitones, next.portaSeconds, sampleRate);
        else
            v.glide.semitones = v.glide.target = next.fineSemitones;
        v.pitchRatio = std::exp2 (static_cast<double> (v.glide.semitones) / 12.0);
        if (settings.attack > 0.0f)
        {
            v.stage = Stage::attack;
            v.level = 0.0f;
        }
        else
        {
            v.stage = settings.decay > 0.0f ? Stage::decay : Stage::sustain;
            v.level = 1.0f;
        }
    }

    void SamplerInstrument::noteOff (int key) noexcept
    {
        if (settings.oneShot)
            return;   // a one-shot sample plays to its end (FL's default sampler behaviour)
        for (auto& v : voices)
            if (v.key == key && v.stage != Stage::off && v.stage != Stage::release)
            {
                if (sustainDown)
                    v.held = true;
                else
                    startRelease (v, settings.release);
            }
    }

    void SamplerInstrument::handle (const juce::uint8* data, int size) noexcept
    {
        if (size < 1)
            return;
        if (expression::Message m; expression::decode (data, size, m))
        {
            if (! pending.store (m))   // a glide: the voices sounding that key move
                for (auto& v : voices)
                    if (v.key == m.key && v.stage != Stage::off)
                        v.glide.setTarget (static_cast<float> (m.semitones()) + v.fine, m.seconds(), sampleRate);
            return;
        }
        const auto status = data[0] & 0xf0;
        if (status == 0x90 && size >= 3 && data[2] > 0)
            noteOn (data[1], static_cast<float> (data[2]) / 127.0f);
        else if ((status == 0x80 || status == 0x90) && size >= 3)
            noteOff (data[1]);
        else if (status == 0xe0 && size >= 3)
        {
            const auto value = (static_cast<int> (data[2]) << 7) | data[1];
            bend = static_cast<float> (std::pow (2.0, (value - 8192) / 8192.0 * 2.0 / 12.0));
        }
        else if (status == 0xb0 && size >= 3)
        {
            const auto cc = data[1];
            const auto value = static_cast<float> (data[2]) / 127.0f;
            if (cc == 7)        volume = value;
            else if (cc == 11)  expression = value;
            else if (cc == 64)
            {
                sustainDown = data[2] >= 64;
                if (! sustainDown)
                    for (auto& v : voices)
                        if (v.held)
                            startRelease (v, settings.release);
            }
            else if (cc == 120 || cc == 123)
                cutAll (cutSeconds);
        }
    }

    void SamplerInstrument::renderVoices (float* left, float* right, int numSamples) noexcept
    {
        if (! hasSample())
            return;
        const auto& buffer = asset->buffer;
        const auto frames = buffer.getNumSamples();
        const auto* srcL = buffer.getReadPointer (0);
        const auto* srcR = buffer.getReadPointer (buffer.getNumChannels() > 1 ? 1 : 0);
        const auto level = volume * expression;
        const auto attackStep = settings.attack > 0.0f ? 1.0f / (settings.attack * sampleRate) : 1.0f;
        const auto decayStep = settings.decay > 0.0f ? (1.0f - settings.sustain) / (settings.decay * sampleRate) : 1.0f;

        for (auto& v : voices)
        {
            if (v.stage == Stage::off)
                continue;
            const auto direction = v.rate * static_cast<double> (bend) * (settings.reverse ? -1.0 : 1.0);
            auto step = direction * v.pitchRatio;
            for (int i = 0; i < numSamples; ++i)
            {
                if (v.glide.advance())
                {
                    v.pitchRatio = std::exp2 (static_cast<double> (v.glide.semitones) / 12.0);
                    step = direction * v.pitchRatio;
                }
                const auto index = static_cast<int> (std::floor (v.position));
                if (index < 0 || index >= frames - 1)
                {
                    v.stage = Stage::off;   // the sample ended
                    break;
                }
                const auto frac = static_cast<float> (v.position - index);
                const auto l = srcL[index] + (srcL[index + 1] - srcL[index]) * frac;
                const auto r = srcR[index] + (srcR[index + 1] - srcR[index]) * frac;

                switch (v.stage)
                {
                    case Stage::attack:
                        v.level += attackStep;
                        if (v.level >= 1.0f) { v.level = 1.0f; v.stage = settings.decay > 0.0f ? Stage::decay : Stage::sustain; }
                        break;
                    case Stage::decay:
                        v.level -= decayStep;
                        if (v.level <= settings.sustain) { v.level = settings.sustain; v.stage = Stage::sustain; }
                        break;
                    case Stage::sustain:
                        v.level = settings.decay > 0.0f ? settings.sustain : 1.0f;
                        break;
                    case Stage::release:
                        v.level -= v.releaseStep;
                        if (v.level <= 0.0f) { v.level = 0.0f; v.stage = Stage::off; }
                        break;
                    case Stage::off:
                        break;
                }
                if (v.stage == Stage::off)
                    break;

                const auto g = v.level * v.gain * level;
                left[i] += l * g * v.panL;
                right[i] += r * g * v.panR;
                v.position += step;
            }
        }
    }

    void SamplerInstrument::render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept
    {
        int done = 0;
        for (const auto meta : events)
        {
            const auto at = std::clamp (meta.samplePosition, 0, numSamples);
            if (at > done)
            {
                renderVoices (left + done, right + done, at - done);
                done = at;
            }
            handle (meta.data, meta.numBytes);
        }
        if (numSamples > done)
            renderVoices (left + done, right + done, numSamples - done);
    }
}
