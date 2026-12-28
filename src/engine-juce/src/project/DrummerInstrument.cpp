#include "DrummerInstrument.h"
#include "SoundFontInstrument.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

namespace ms::engine
{
    namespace drums = model::drummer;

    namespace
    {
        constexpr float chokeSeconds = 0.004f;   // a cut drum fades this fast, without a click
        constexpr int gainStep = 16;             // envelopes are worked out this often and joined by straight lines

        // Built-in sounds ----------------------------------------------------------------
        constexpr double soundRate = 48000.0;
        constexpr double longestSound = 6.0;        // seconds; crashes are faded out here
        constexpr float silence = 0.0006f;          // -64 dB below the peak ends a sound

        [[nodiscard]] std::unique_ptr<BuiltInInstrument> factoryPlayer (const drums::FactorySound& sound, std::string& error)
        {
            if (! sound.gm)
            {
                const auto kind = model::instrumentKindFromString (sound.kind);
                return kind ? createBuiltInInstrument (*kind, sound.style) : nullptr;
            }
            auto bank = openSoundFont ({}, error);
            if (bank == nullptr)
                return nullptr;
            return std::make_unique<SoundFontInstrument> (std::move (bank), 128, sound.kit);
        }

        /** One hit, rendered until it has died away. */
        [[nodiscard]] juce::AudioBuffer<float> renderHit (const drums::FactorySound& sound, int velocity, std::string& error)
        {
            auto player = factoryPlayer (sound, error);
            if (player == nullptr)
                return {};
            player->prepare (soundRate);
            constexpr int block = 2048;
            const auto longest = static_cast<int> (soundRate * longestSound);
            juce::AudioBuffer<float> out (2, longest);
            out.clear();
            const auto key = sound.gm ? sound.note : 60;
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, key, static_cast<juce::uint8> (velocity)), 0);
            float peak = 0.0f;
            int done = 0, quiet = 0;
            while (done < longest)
            {
                const auto n = std::min (block, longest - done);
                player->render (out.getWritePointer (0, done), out.getWritePointer (1, done), n, midi);
                midi.clear();
                const auto now = out.getMagnitude (done, n);
                peak = std::max (peak, now);
                done += n;
                quiet = now <= peak * silence ? quiet + n : 0;
                if (quiet >= static_cast<int> (soundRate * 0.15))   // a clap or a guiro has gaps
                    break;
            }
            int first = 0, last = done;
            auto loud = [&out, peak] (int i) { return std::max (std::abs (out.getSample (0, i)), std::abs (out.getSample (1, i))) > peak * silence; };
            while (last > 1 && ! loud (last - 1))
                --last;
            while (first < last - 1 && ! loud (first))
                ++first;
            const auto frames = std::max (2, last - first);
            juce::AudioBuffer<float> trimmed (2, frames);
            for (int c = 0; c < 2; ++c)
                trimmed.copyFrom (c, 0, out, c, std::min (first, done - frames), frames);
            const auto fade = std::min (frames, static_cast<int> (soundRate * (done >= longest ? 0.8 : 0.003)));
            trimmed.applyGainRamp (frames - fade, fade, 1.0f, 0.0f);
            // Most drums are recorded in mono: keep one channel of those.
            const auto* l = trimmed.getReadPointer (0);
            const auto* r = trimmed.getReadPointer (1);
            if (std::equal (l, l + frames, r, [peak] (float a, float b) { return std::abs (a - b) <= peak * 1.0e-4f; }))
                trimmed.setSize (1, frames, true);
            return trimmed;
        }

        /** Softer strikes are rounder: a gentle one-pole low-pass. */
        void soften (juce::AudioBuffer<float>& buffer, int strike)
        {
            if (strike >= 120)
                return;
            const auto cutoff = 3500.0f * std::pow (4.6f, static_cast<float> (strike) / 120.0f);   // 3.5 kHz .. 16 kHz
            const auto a = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * cutoff / static_cast<float> (soundRate));
            for (int c = 0; c < buffer.getNumChannels(); ++c)
            {
                auto* data = buffer.getWritePointer (c);
                float state = 0.0f;
                for (int i = 0; i < buffer.getNumSamples(); ++i)
                    data[i] = state += a * (data[i] - state);
            }
        }

        [[nodiscard]] float peakOf (const juce::AudioBuffer<float>& b) { return b.getMagnitude (0, b.getNumSamples()); }

        void measurePeaks (AudioAsset& asset)
        {
            const auto frames = asset.buffer.getNumSamples();
            for (int c = 0; c < std::min (2, asset.buffer.getNumChannels()); ++c)
            {
                auto& peaks = asset.channelPeaks[static_cast<size_t> (c)];
                const auto* data = asset.buffer.getReadPointer (c);
                for (int from = 0; from < frames; from += AudioAsset::framesPerPeak)
                {
                    const auto to = std::min (frames, from + AudioAsset::framesPerPeak);
                    float lo = 0.0f, hi = 0.0f, sum = 0.0f;
                    for (int i = from; i < to; ++i)
                    {
                        lo = std::min (lo, data[i]);
                        hi = std::max (hi, data[i]);
                        sum += data[i] * data[i];
                    }
                    peaks.push_back (AudioAsset::PeakStats::pack (lo, hi, std::sqrt (sum / static_cast<float> (to - from))));
                }
            }
        }

        struct FactoryCache
        {
            std::mutex lock;
            std::map<std::string, std::weak_ptr<const AudioAsset>> sounds;
            std::map<std::string, float> hardPeaks;   // by sound without its strike
            int sessions = 0;
            std::shared_ptr<SoundFontBank> drumSet;   // held during a session
        };
        FactoryCache& factoryCache()
        {
            static FactoryCache cache;
            return cache;
        }
    }

    FactoryDrumSession::FactoryDrumSession()
    {
        const std::scoped_lock guard (factoryCache().lock);
        ++factoryCache().sessions;
    }
    FactoryDrumSession::~FactoryDrumSession()
    {
        auto& cache = factoryCache();
        const std::scoped_lock guard (cache.lock);
        if (--cache.sessions == 0)
            cache.drumSet.reset();
    }

    std::shared_ptr<const AudioAsset> factoryDrumSound (const std::string& id, std::string& error)
    {
        drums::FactorySound sound;
        if (! drums::parseFactorySound (id, sound))
        {
            error = "unknown built-in drum sound " + id;
            return nullptr;
        }
        auto& cache = factoryCache();
        const std::scoped_lock guard (cache.lock);
        if (const auto it = cache.sounds.find (id); it != cache.sounds.end())
            if (auto alive = it->second.lock())
                return alive;

        if (sound.gm && cache.sessions > 0 && cache.drumSet == nullptr)
            cache.drumSet = openSoundFont ({}, error);
        auto asset = std::make_shared<AudioAsset>();
        asset->sampleRate = soundRate;
        asset->buffer = renderHit (sound, sound.strike, error);
        if (asset->buffer.getNumSamples() == 0)
            return nullptr;
        soften (asset->buffer, sound.strike);

        // Every strike is as loud as the hardest one: how hard a pad is hit sets the level when it plays.
        const auto stem = id.substr (0, id.rfind (':'));
        auto hard = cache.hardPeaks.find (stem);
        if (hard == cache.hardPeaks.end())
            hard = cache.hardPeaks.emplace (stem, peakOf (renderHit (sound, 127, error))).first;
        if (const auto peak = peakOf (asset->buffer); peak > 1.0e-6f)
            asset->buffer.applyGain (hard->second / peak);
        measurePeaks (*asset);
        cache.sounds[id] = asset;
        return asset;
    }

    // ------------------------------------------------------------------------------------
    DrummerInstrument::DrummerInstrument (const drums::Kit& first, DrummerSounds sounds)
    {
        lastLayer.fill (-1);
        setKit (first, std::move (sounds));
    }

    DrummerInstrument::~DrummerInstrument() = default;

    std::unique_ptr<const DrummerInstrument::Compiled> DrummerInstrument::compile (const drums::Kit& source, DrummerSounds sounds, std::uint64_t serial)
    {
        auto out = std::make_unique<Compiled>();
        out->serial = serial;
        const bool anySolo = std::any_of (source.pads.begin(), source.pads.end(), [] (const auto& p) { return p.solo; });
        for (size_t i = 0; i < out->pads.size() && i < source.pads.size(); ++i)
        {
            const auto& from = source.pads[i];
            auto& to = out->pads[i];
            to.note = from.note;
            to.cut = from.cut;
            to.cutBy = from.cutBy;
            to.volume = from.volume;
            to.pan = from.pan;
            to.pitch = from.pitch;
            to.audible = ! from.muted && (! anySolo || from.solo);
            to.scaleVolume = from.scaleVolume;
            to.play = from.layerPlay;
            to.volumeEnv = from.volumeEnv;
            to.panEnv = from.panEnv;
            for (size_t l = 0; l < from.layers.size() && l < static_cast<size_t> (drums::maxLayers); ++l)
            {
                const auto& layer = from.layers[l];
                auto sound = i < sounds.size() && l < sounds[i].size() ? sounds[i][l] : nullptr;
                if (sound != nullptr && sound->buffer.getNumSamples() < 2)
                    sound = nullptr;
                to.layers.push_back ({ std::move (sound), layer.volume, layer.pan, layer.tune, layer.reverse, layer.lowVelocity, layer.highVelocity });
            }
        }
        return out;
    }

    void DrummerInstrument::setKit (const drums::Kit& next, DrummerSounds sounds)
    {
        kits.push_back (compile (next, std::move (sounds), ++lastSerial));
        incoming.store (kits.back().get(), std::memory_order_release);
        // The audio thread only ever moves on to a newer kit, so kits older than the oldest it
        // reported are out of its reach.
        const auto oldest = oldestInUse.load (std::memory_order_acquire);
        kits.erase (std::remove_if (kits.begin(), kits.end(), [oldest] (const auto& k) { return k->serial < oldest; }), kits.end());
    }

    void DrummerInstrument::prepare (double sr)
    {
        sampleRate = static_cast<float> (sr > 0.0 ? sr : 48000.0);
        allNotesOff();
        bend = channelVolume = channelExpression = 1.0f;
        dice = {};              // the same song renders the same way every time
        lastLayer.fill (-1);
    }

    void DrummerInstrument::allNotesOff() noexcept
    {
        for (auto& v : voices)
            v = {};
        pending.clear();
    }

    DrummerHits DrummerInstrument::hits() const noexcept
    {
        DrummerHits out;
        for (size_t i = 0; i < hitCounts.size(); ++i)
        {
            out.counts[i] = hitCounts[i].load (std::memory_order_acquire);
            out.velocities[i] = hitVelocities[i].load (std::memory_order_relaxed);
        }
        return out;
    }

    // Playing ------------------------------------------------------------------------------
    namespace
    {
        [[nodiscard]] float envelopeLevel (const drums::Envelope& e, float seconds) noexcept
        {
            if (seconds < e.attack)
                return drums::bendCurve (seconds / e.attack, e.attackBend);
            seconds -= e.attack;
            if (seconds < e.decay)
                return 1.0f + (e.sustain - 1.0f) * drums::bendCurve (seconds / e.decay, e.decayBend);
            return e.sustain;
        }

        [[nodiscard]] float releaseLevel (const drums::Envelope& e, float from, float seconds) noexcept
        {
            return seconds < e.release ? from * (1.0f - drums::bendCurve (seconds / e.release, e.releaseBend)) : 0.0f;
        }

        /** Catmull-Rom between four neighbouring samples; exact at whole positions. */
        [[nodiscard]] float interpolate (const float* d, int frames, int i, float t) noexcept
        {
            const auto b = d[i], c = d[i + 1];
            const auto a = i > 0 ? d[i - 1] : b;
            const auto e = i + 2 < frames ? d[i + 2] : c;
            return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - e + t * (3.0f * (b - c) + e - a)));
        }
    }

    void DrummerInstrument::targetGains (const Voice& v, const Pad& pad, float& left, float& right) const noexcept
    {
        auto level = pad.audible ? v.hitGain * pad.volume * channelVolume * channelExpression : 0.0f;
        if (pad.volumeEnv.on)
            level *= v.released ? releaseLevel (pad.volumeEnv, v.volumeAtRelease, v.releaseTime) : envelopeLevel (pad.volumeEnv, v.time);
        auto pan = pad.pan + v.layerPan;
        if (pad.panEnv.on)
            pan += pad.panEnv.amount * (v.released ? releaseLevel (pad.panEnv, v.panAtRelease, v.releaseTime) : envelopeLevel (pad.panEnv, v.time));
        pan = std::clamp (pan, -1.0f, 1.0f);
        // Balance: the middle leaves the sound as recorded; turning takes one side away.
        left = level * (pan > 0.0f ? 1.0f - pan : 1.0f);
        right = level * (pan < 0.0f ? 1.0f + pan : 1.0f);
    }

    void DrummerInstrument::chokeVoice (Voice& v) noexcept
    {
        if (v.sound != nullptr && v.chokeStep <= 0.0f)
            v.chokeStep = 1.0f / std::max (1.0f, chokeSeconds * sampleRate);
    }

    void DrummerInstrument::start (int padIndex, int key, const Layer& layer, float gain, const expression::NextNote& extra) noexcept
    {
        if (layer.sound == nullptr)
            return;
        auto* target = &voices[0];
        for (auto& v : voices)
        {
            if (v.sound == nullptr) { target = &v; break; }
            if (v.age < target->age) target = &v;
        }
        auto& v = *target;
        v = {};
        v.sound = layer.sound.get();
        v.serial = kit->serial;
        v.age = ++counter;
        v.pad = padIndex;
        v.key = key;
        v.hitGain = gain * layer.volume;
        v.layerPan = layer.pan + (extra.pan - 0.5f) * 2.0f;
        v.tune = layer.tune + extra.fineSemitones;
        v.reverse = layer.reverse;
        v.baseRate = v.sound->sampleRate / static_cast<double> (sampleRate);
        v.position = v.reverse ? static_cast<double> (v.sound->buffer.getNumSamples() - 2) : 0.0;
        targetGains (v, kit->pads[static_cast<size_t> (padIndex)], v.left, v.right);
    }

    void DrummerInstrument::hit (int padIndex, int key, int velocity, const expression::NextNote& extra) noexcept
    {
        const auto at = static_cast<size_t> (padIndex);
        const auto& pad = kit->pads[at];
        hitVelocities[at].store (velocity, std::memory_order_relaxed);
        hitCounts[at].fetch_add (1, std::memory_order_release);
        if (! pad.audible)
            return;
        if (pad.cut > 0)
            for (auto& v : voices)
                if (v.sound != nullptr && kit->pads[static_cast<size_t> (v.pad)].cutBy == pad.cut)
                    chokeVoice (v);

        std::array<int, static_cast<size_t> (drums::maxLayers)> matching {};
        int count = 0;
        for (size_t i = 0; i < pad.layers.size() && count < drums::maxLayers; ++i)
            if (velocity >= pad.layers[i].low && velocity <= pad.layers[i].high)
                matching[static_cast<size_t> (count++)] = static_cast<int> (i);
        if (count == 0)
            return;

        const auto strength = static_cast<float> (velocity) / 127.0f;
        const auto gain = pad.scaleVolume ? strength * strength : 1.0f;
        if (pad.play == drums::LayerPlay::together || count == 1)
        {
            for (int i = 0; i < count; ++i)
                start (padIndex, key, pad.layers[static_cast<size_t> (matching[static_cast<size_t> (i)])], gain, extra);
            lastLayer[at] = matching[0];
            return;
        }

        int pick = 0, previous = -1;
        for (int i = 0; i < count; ++i)
            if (matching[static_cast<size_t> (i)] == lastLayer[at])
                previous = i;
        const auto roll = [this] (int sides) { return std::min (sides - 1, static_cast<int> ((dice.next() * 0.5f + 0.5f) * static_cast<float> (sides))); };
        if (pad.play == drums::LayerPlay::cycle)
            pick = (previous + 1) % count;
        else if (pad.play == drums::LayerPlay::randomFresh && previous >= 0)
        {
            pick = roll (count - 1);
            if (pick >= previous)
                ++pick;
        }
        else
            pick = roll (count);
        lastLayer[at] = matching[static_cast<size_t> (pick)];
        start (padIndex, key, pad.layers[static_cast<size_t> (lastLayer[at])], gain, extra);
    }

    void DrummerInstrument::noteOn (int key, int velocity) noexcept
    {
        const auto extra = pending.take (key);
        for (int i = 0; i < drums::padCount; ++i)
            if (kit->pads[static_cast<size_t> (i)].note == key)
                hit (i, key, velocity, extra);
    }

    void DrummerInstrument::noteOff (int key) noexcept
    {
        for (auto& v : voices)
            if (v.sound != nullptr && v.key == key && ! v.released)
            {
                const auto& pad = kit->pads[static_cast<size_t> (v.pad)];
                v.volumeAtRelease = envelopeLevel (pad.volumeEnv, v.time);
                v.panAtRelease = envelopeLevel (pad.panEnv, v.time);
                v.released = true;   // without an envelope the sound simply plays to its end
            }
    }

    void DrummerInstrument::handle (const juce::uint8* data, int size) noexcept
    {
        if (size < 1)
            return;
        if (expression::Message m; expression::decode (data, size, m))
        {
            (void) pending.store (m);   // slides mean nothing to a drum
            return;
        }
        const auto status = data[0] & 0xf0;
        if (size < 3)
            return;
        if (status == 0x90 && data[2] > 0)
            noteOn (data[1], data[2]);
        else if (status == 0x80 || status == 0x90)
            noteOff (data[1]);
        else if (status == 0xe0)
            bend = std::exp2 (static_cast<float> (((static_cast<int> (data[2]) << 7) | data[1]) - 8192) / 8192.0f * 2.0f / 12.0f);
        else if (status == 0xb0)
        {
            const auto value = static_cast<float> (data[2]) / 127.0f;
            if (data[1] == 7)
                channelVolume = value;
            else if (data[1] == 11)
                channelExpression = value;
            else if (data[1] == 120 || data[1] == 123)
                for (auto& v : voices)
                    chokeVoice (v);
        }
    }

    void DrummerInstrument::renderVoices (const Routes& routes, int offset, int numSamples) noexcept
    {
        for (auto& v : voices)
        {
            if (v.sound == nullptr)
                continue;
            const auto& pad = kit->pads[static_cast<size_t> (v.pad)];
            const auto& route = routes[static_cast<size_t> (v.pad)];
            const auto& buffer = v.sound->buffer;
            const auto frames = buffer.getNumSamples();
            const auto* srcL = buffer.getReadPointer (0);
            const auto* srcR = buffer.getReadPointer (buffer.getNumChannels() > 1 ? 1 : 0);
            const auto rate = v.baseRate * static_cast<double> (bend * std::exp2 ((pad.pitch + v.tune) / 12.0f)) * (v.reverse ? -1.0 : 1.0);

            for (int done = 0; done < numSamples && v.sound != nullptr;)
            {
                const auto n = std::min (gainStep, numSamples - done);
                const auto seconds = static_cast<float> (n) / sampleRate;
                v.time += seconds;
                if (v.released)
                    v.releaseTime += seconds;
                float toLeft = 0.0f, toRight = 0.0f;
                targetGains (v, pad, toLeft, toRight);
                const auto stepLeft = (toLeft - v.left) / static_cast<float> (n), stepRight = (toRight - v.right) / static_cast<float> (n);
                auto* outL = route.left != nullptr ? route.left + offset + done : nullptr;
                auto* outR = route.right != nullptr ? route.right + offset + done : nullptr;
                for (int i = 0; i < n; ++i)
                {
                    const auto index = static_cast<int> (std::floor (v.position));
                    if (index < 0 || index >= frames - 1 || v.choke <= 0.0f)
                    {
                        v.sound = nullptr;
                        break;
                    }
                    if (outL != nullptr && outR != nullptr)
                    {
                        const auto t = static_cast<float> (v.position - index);
                        outL[i] += interpolate (srcL, frames, index, t) * v.left * v.choke * route.gainLeft;
                        outR[i] += interpolate (srcR, frames, index, t) * v.right * v.choke * route.gainRight;
                    }
                    v.left += stepLeft;
                    v.right += stepRight;
                    v.choke -= v.chokeStep;
                    v.position += rate;
                }
                v.left = toLeft;
                v.right = toRight;
                done += n;
            }

            // An envelope that has reached nothing frees its voice.
            if (v.sound != nullptr && pad.volumeEnv.on
                && ((v.released && v.releaseTime >= pad.volumeEnv.release)
                    || (pad.volumeEnv.sustain <= 0.0f && v.time >= pad.volumeEnv.attack + pad.volumeEnv.decay)))
                v.sound = nullptr;
        }
    }

    void DrummerInstrument::render (float* left, float* right, int numSamples, const juce::MidiBuffer& events) noexcept
    {
        Routes routes;
        routes.fill ({ left, right, 1.0f, 1.0f });
        renderRouted (routes, numSamples, events);
    }

    void DrummerInstrument::renderRouted (const Routes& routes, int numSamples, const juce::MidiBuffer& events) noexcept
    {
        kit = incoming.load (std::memory_order_acquire);
        int done = 0;
        for (const auto meta : events)
        {
            const auto at = std::clamp (meta.samplePosition, 0, numSamples);
            if (at > done)
            {
                renderVoices (routes, done, at - done);
                done = at;
            }
            handle (meta.data, meta.numBytes);
        }
        if (numSamples > done)
            renderVoices (routes, done, numSamples - done);

        auto oldest = kit->serial;
        for (const auto& v : voices)
            if (v.sound != nullptr)
                oldest = std::min (oldest, v.serial);
        oldestInUse.store (oldest, std::memory_order_release);
    }
}
