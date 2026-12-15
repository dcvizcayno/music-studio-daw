#include "SamplerInstrument.h"

#include <algorithm>
#include <cmath>

namespace ms::engine
{
    namespace
    {
        constexpr float cutSeconds = 0.004f;   // how fast a cut group or CC 120 silences a voice (no click)

        [[nodiscard]] bool assetPlayable (const AudioAsset* a) noexcept
        {
            return a != nullptr && a->buffer.getNumSamples() > 1;
        }
    }

    SamplerInstrument::SamplerInstrument (std::shared_ptr<const AudioAsset> sample, const model::SamplerSettings& s,
                                          std::vector<SamplerZoneAsset> multiZones)
        : asset (std::move (sample)), zones (std::move (multiZones)), settings (s)
    {
        lastKeyVelocity.fill (100);
    }

    bool SamplerInstrument::hasSample() const noexcept
    {
        if (assetPlayable (asset.get()))
            return true;
        for (const auto& z : zones)
            if (assetPlayable (z.asset.get()))
                return true;
        return false;
    }

    void SamplerInstrument::prepare (double sr)
    {
        sampleRate = static_cast<float> (sr > 0.0 ? sr : 48000.0);
        allNotesOff();
        bend = 1.0f;
        volume = expression = 1.0f;
        sustainDown = false;
        rrCounter.fill (0);
        lastKeyVelocity.fill (100);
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

    void SamplerInstrument::triggerZone (const AudioAsset* sample, int key, int rootKey, float tuneCents,
                                         float gainDb, float velocity, bool releaseVoice) noexcept
    {
        if (! assetPlayable (sample))
            return;

        Voice* target = &voices[0];
        for (auto& v : voices)
        {
            if (v.stage == Stage::off) { target = &v; break; }
            if (v.age < target->age) target = &v;
        }

        auto& v = *target;
        v = {};
        v.key = key;
        v.sample = sample;
        v.isReleaseSample = releaseVoice;
        v.age = ++counter;
        const float zoneGain = std::pow (10.0f, std::clamp (gainDb, -24.0f, 12.0f) / 20.0f);
        v.gain = (releaseVoice ? std::max (0.15f, velocity) : (velocity * velocity)) * zoneGain;
        const auto semitones = static_cast<double> (key - rootKey) + static_cast<double> (settings.pitch)
                             + static_cast<double> (tuneCents) / 100.0;
        v.rate = sample->sampleRate / static_cast<double> (sampleRate) * std::pow (2.0, semitones / 12.0);
        v.position = (! releaseVoice && settings.reverse) ? static_cast<double> (sample->buffer.getNumSamples() - 2) : 0.0;
        const auto next = releaseVoice ? expression::NextNote {} : pending.take (key);
        v.fine = next.fineSemitones;
        expression::panGains (next.pan, v.panL, v.panR);
        if (! releaseVoice && next.portaSeconds > 0.0f)
            v.glide.start (next.portaFrom + next.fineSemitones, next.fineSemitones, next.portaSeconds, sampleRate);
        else
            v.glide.semitones = v.glide.target = next.fineSemitones;
        v.pitchRatio = std::exp2 (static_cast<double> (v.glide.semitones) / 12.0);
        if (! releaseVoice && settings.attack > 0.0f)
        {
            v.stage = Stage::attack;
            v.level = 0.0f;
        }
        else
        {
            v.stage = (! releaseVoice && settings.decay > 0.0f) ? Stage::decay : Stage::sustain;
            v.level = 1.0f;
        }
    }

    void SamplerInstrument::noteOn (int key, int vel7) noexcept
    {
        if (! hasSample())
            return;
        const int clampedKey = std::clamp (key, 0, 127);
        const int clampedVel = std::clamp (vel7, 1, 127);
        lastKeyVelocity[static_cast<size_t> (clampedKey)] = clampedVel;
        const float velocity = static_cast<float> (clampedVel) / 127.0f;

        if (settings.cutGroup > 0)
            cutAll (cutSeconds);

        if (zones.empty())
        {
            triggerZone (asset.get(), clampedKey, settings.rootKey, 0.0f, 0.0f, velocity, false);
            return;
        }

        // Collect up to 16 matching non-release zones on the stack (zero heap allocations).
        std::array<const SamplerZoneAsset*, 16> direct {};
        int directCount = 0;
        std::array<int, 16> seenGroups {};
        int seenGroupCount = 0;

        for (const auto& z : zones)
        {
            if (z.zone.releaseTrigger || ! assetPlayable (z.asset.get()))
                continue;
            if (clampedKey < z.zone.lowKey || clampedKey > z.zone.highKey)
                continue;
            if (clampedVel < z.zone.lowVelocity || clampedVel > z.zone.highVelocity)
                continue;

            if (z.zone.roundRobinGroup <= 0)
            {
                if (directCount < 16)
                    direct[static_cast<size_t> (directCount++)] = &z;
            }
            else
            {
                bool already = false;
                for (int g = 0; g < seenGroupCount; ++g)
                    if (seenGroups[static_cast<size_t> (g)] == z.zone.roundRobinGroup)
                        already = true;
                if (! already && seenGroupCount < 16)
                    seenGroups[static_cast<size_t> (seenGroupCount++)] = z.zone.roundRobinGroup;
            }
        }

        for (int i = 0; i < directCount; ++i)
        {
            const auto& z = *direct[static_cast<size_t> (i)];
            triggerZone (z.asset.get(), clampedKey, z.zone.rootKey, z.zone.tuneCents, z.zone.gainDb, velocity, false);
        }

        // Round-robin selection: strictly cycle through alternate takes in each active RR group per key.
        if (seenGroupCount > 0)
        {
            const std::uint32_t rrStep = rrCounter[static_cast<size_t> (clampedKey)]++;
            for (int g = 0; g < seenGroupCount; ++g)
            {
                const int group = seenGroups[static_cast<size_t> (g)];
                std::array<const SamplerZoneAsset*, 16> groupMatches {};
                int matchCount = 0;
                for (const auto& z : zones)
                {
                    if (z.zone.releaseTrigger || z.zone.roundRobinGroup != group || ! assetPlayable (z.asset.get()))
                        continue;
                    if (clampedKey < z.zone.lowKey || clampedKey > z.zone.highKey)
                        continue;
                    if (clampedVel < z.zone.lowVelocity || clampedVel > z.zone.highVelocity)
                        continue;
                    if (matchCount < 16)
                        groupMatches[static_cast<size_t> (matchCount++)] = &z;
                }
                if (matchCount > 0)
                {
                    const auto& chosen = *groupMatches[static_cast<size_t> (rrStep % static_cast<std::uint32_t> (matchCount))];
                    triggerZone (chosen.asset.get(), clampedKey, chosen.zone.rootKey,
                                 chosen.zone.tuneCents, chosen.zone.gainDb, velocity, false);
                }
            }
        }
    }

    void SamplerInstrument::triggerReleaseZones (int key, int vel7) noexcept
    {
        if (zones.empty())
            return;
        const int clampedKey = std::clamp (key, 0, 127);
        const int clampedVel = std::clamp (vel7, 1, 127);
        const float velocity = static_cast<float> (clampedVel) / 127.0f;
        for (const auto& z : zones)
        {
            if (! z.zone.releaseTrigger || ! assetPlayable (z.asset.get()))
                continue;
            if (clampedKey < z.zone.lowKey || clampedKey > z.zone.highKey)
                continue;
            if (clampedVel < z.zone.lowVelocity || clampedVel > z.zone.highVelocity)
                continue;
            triggerZone (z.asset.get(), clampedKey, z.zone.rootKey, z.zone.tuneCents, z.zone.gainDb, velocity, true);
        }
    }

    void SamplerInstrument::noteOff (int key) noexcept
    {
        const int clampedKey = std::clamp (key, 0, 127);
        bool hadActiveVoice = false;
        for (auto& v : voices)
            if (v.key == clampedKey && ! v.isReleaseSample && v.stage != Stage::off && v.stage != Stage::release)
            {
                hadActiveVoice = true;
                if (sustainDown)
                    v.held = true;
                else if (! settings.oneShot)
                    startRelease (v, settings.release);
            }
        if (hadActiveVoice && ! sustainDown)
            triggerReleaseZones (clampedKey, lastKeyVelocity[static_cast<size_t> (clampedKey)]);
    }

    void SamplerInstrument::handle (const juce::uint8* data, int size) noexcept
    {
        if (size < 1)
            return;
        if (expression::Message m; expression::decode (data, size, m))
        {
            if (! pending.store (m))   // a glide: the voices sounding that key move
                for (auto& v : voices)
                    if (v.key == m.key && ! v.isReleaseSample && v.stage != Stage::off)
                        v.glide.setTarget (static_cast<float> (m.semitones()) + v.fine, m.seconds(), sampleRate);
            return;
        }
        const auto status = data[0] & 0xf0;
        if (status == 0x90 && size >= 3 && data[2] > 0)
            noteOn (data[1], data[2]);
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
                {
                    std::array<bool, 128> releasedKeys {};
                    for (auto& v : voices)
                        if (v.held && ! v.isReleaseSample)
                        {
                            if (v.key >= 0 && v.key < 128)
                                releasedKeys[static_cast<size_t> (v.key)] = true;
                            if (! settings.oneShot)
                                startRelease (v, settings.release);
                            else
                                v.held = false;
                        }
                    for (int k = 0; k < 128; ++k)
                        if (releasedKeys[static_cast<size_t> (k)])
                            triggerReleaseZones (k, lastKeyVelocity[static_cast<size_t> (k)]);
                }
            }
            else if (cc == 120 || cc == 123)
                cutAll (cutSeconds);
        }
    }

    void SamplerInstrument::renderVoices (float* left, float* right, int numSamples) noexcept
    {
        if (! hasSample())
            return;
        const auto level = volume * expression;
        const auto attackStep = settings.attack > 0.0f ? 1.0f / (settings.attack * sampleRate) : 1.0f;
        const auto decayStep = settings.decay > 0.0f ? (1.0f - settings.sustain) / (settings.decay * sampleRate) : 1.0f;

        for (auto& v : voices)
        {
            if (v.stage == Stage::off || ! assetPlayable (v.sample))
                continue;
            const auto& buffer = v.sample->buffer;
            const auto frames = buffer.getNumSamples();
            const auto* srcL = buffer.getReadPointer (0);
            const auto* srcR = buffer.getReadPointer (buffer.getNumChannels() > 1 ? 1 : 0);
            const auto direction = v.rate * static_cast<double> (bend) * ((! v.isReleaseSample && settings.reverse) ? -1.0 : 1.0);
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

                if (! v.isReleaseSample)
                {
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
                }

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
