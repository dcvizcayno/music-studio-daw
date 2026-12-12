#include <ms/model/Synth.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace ms::model::synth
{
    namespace
    {
        constexpr const char* waves[] { "Saw", "Square", "Triangle", "Sine", "Noise" };
        constexpr const char* filterModes[] { "Low-pass", "High-pass", "Band-pass" };
        constexpr const char* lfoWaves[] { "Sine", "Triangle", "Square", "Saw" };
        constexpr const char* lfoTargets[] { "Off", "Pitch", "Cutoff", "Volume", "Pan" };

        using K = ParamKind;
        const std::array<Param, 34> table { {
            { "osc1Wave",  "Wave",     "",   0, 4, &Patch::osc1Wave,  K::choice, false, waves, "Oscillator 1" },
            { "osc1Semi",  "Semi",     "st", -24, 24, &Patch::osc1Semi, K::steps, false, {}, "Oscillator 1" },
            { "osc1Fine",  "Fine",     "ct", -100, 100, &Patch::osc1Fine, K::knob, false, {}, "Oscillator 1" },
            { "osc1Level", "Level",    "%",  0, 1, &Patch::osc1Level, K::knob, false, {}, "Oscillator 1" },
            { "osc2Wave",  "Wave",     "",   0, 4, &Patch::osc2Wave,  K::choice, false, waves, "Oscillator 2" },
            { "osc2Semi",  "Semi",     "st", -24, 24, &Patch::osc2Semi, K::steps, false, {}, "Oscillator 2" },
            { "osc2Fine",  "Fine",     "ct", -100, 100, &Patch::osc2Fine, K::knob, false, {}, "Oscillator 2" },
            { "osc2Level", "Level",    "%",  0, 1, &Patch::osc2Level, K::knob, false, {}, "Oscillator 2" },
            { "pulseWidth", "Width",   "%",  0.05f, 0.95f, &Patch::pulseWidth, K::knob, false, {}, "Mix" },
            { "subLevel",  "Sub",      "%",  0, 1, &Patch::subLevel, K::knob, false, {}, "Mix" },
            { "noiseLevel", "Noise",   "%",  0, 1, &Patch::noiseLevel, K::knob, false, {}, "Mix" },
            { "unison",    "Voices",   "",   1, static_cast<float> (maxUnison), &Patch::unison, K::steps, false, {}, "Unison" },
            { "unisonDetune", "Detune", "ct", 0, 100, &Patch::unisonDetune, K::knob, false, {}, "Unison" },
            { "unisonSpread", "Spread", "%", 0, 1, &Patch::unisonSpread, K::knob, false, {}, "Unison" },
            { "filterMode", "Mode",    "",   0, 2, &Patch::filterMode, K::choice, false, filterModes, "Filter" },
            { "cutoff",    "Cutoff",   "Hz", 20, 20000, &Patch::cutoff, K::knob, true, {}, "Filter" },
            { "resonance", "Resonance", "",  0.5f, 10, &Patch::resonance, K::knob, true, {}, "Filter" },
            { "envAmount", "Env amount", "Hz", 0, 12000, &Patch::envAmount, K::knob, false, {}, "Filter" },
            { "keyTrack",  "Key track", "%", 0, 1, &Patch::keyTrack, K::knob, false, {}, "Filter" },
            { "velocityToFilter", "Velocity", "%", 0, 1, &Patch::velocityToFilter, K::knob, false, {}, "Filter" },
            { "filterAttack", "Attack", "s", 0, 5, &Patch::filterAttack, K::knob, false, {}, "Filter envelope" },
            { "filterDecay", "Decay",  "s",  0.01f, 10, &Patch::filterDecay, K::knob, true, {}, "Filter envelope" },
            { "filterSustain", "Sustain", "%", 0, 1, &Patch::filterSustain, K::knob, false, {}, "Filter envelope" },
            { "filterRelease", "Release", "s", 0.01f, 10, &Patch::filterRelease, K::knob, true, {}, "Filter envelope" },
            { "attack",    "Attack",   "s",  0.001f, 10, &Patch::attack, K::knob, true, {}, "Volume envelope" },
            { "decay",     "Decay",    "s",  0.001f, 10, &Patch::decay, K::knob, true, {}, "Volume envelope" },
            { "sustain",   "Sustain",  "%",  0, 1, &Patch::sustain, K::knob, false, {}, "Volume envelope" },
            { "release",   "Release",  "s",  0.001f, 10, &Patch::release, K::knob, true, {}, "Volume envelope" },
            { "lfoWave",   "Wave",     "",   0, 3, &Patch::lfoWave, K::choice, false, lfoWaves, "LFO" },
            { "lfoRate",   "Rate",     "Hz", 0.05f, 20, &Patch::lfoRate, K::knob, true, {}, "LFO" },
            { "lfoDepth",  "Depth",    "%",  0, 1, &Patch::lfoDepth, K::knob, false, {}, "LFO" },
            { "lfoTarget", "Target",   "",   0, 4, &Patch::lfoTarget, K::choice, false, lfoTargets, "LFO" },
            { "glide",     "Glide",    "s",  0, 2, &Patch::glide, K::knob, false, {}, "Output" },
            { "level",     "Level",    "%",  0, 2, &Patch::level, K::knob, false, {}, "Output" },
        } };

        /** One of the four original sounds, in the numbers the synth always used. */
        Patch legacy (float a, float d, float s, float r, float sawMix, float subMix, float cutoff, float envAmount, float resonance, float detune)
        {
            Patch p;
            p.attack = a; p.decay = d; p.sustain = s; p.release = r;
            // Two saws at freq * (1 + detune) and freq * (1 - detune), each half of the saw mix.
            p.osc1Level = p.osc2Level = 0.5f * sawMix;
            p.osc1Fine = static_cast<float> (1200.0 * std::log2 (1.0 + static_cast<double> (detune)));
            p.osc2Fine = static_cast<float> (1200.0 * std::log2 (1.0 - static_cast<double> (detune)));
            p.subLevel = subMix;
            p.cutoff = cutoff; p.envAmount = envAmount; p.resonance = resonance;
            return p;
        }

        std::vector<Preset> makePresets()
        {
            std::vector<Preset> list {
                { "bass", "Bass", "bass", "Round saw bass with a sub, plucky filter.", legacy (0.003f, 0.25f, 0.65f, 0.08f, 0.15f, 0.55f, 420.0f, 900.0f, 0.9f, 0.0f) },
                { "keys", "Keys", "keys", "Soft electric keys, the synth's default sound.", legacy (0.008f, 0.6f, 0.45f, 0.35f, 0.55f, 0.0f, 1400.0f, 2200.0f, 0.75f, 0.006f) },
                { "lead", "Lead", "lead", "Bright detuned saw lead.", legacy (0.005f, 0.2f, 0.7f, 0.15f, 0.9f, 0.0f, 1800.0f, 2500.0f, 1.2f, 0.008f) },
                { "pad", "Pad", "pad", "Slow, wide saw pad.", legacy (0.6f, 1.0f, 0.8f, 1.2f, 0.7f, 0.0f, 900.0f, 500.0f, 0.7f, 0.012f) },
            };
            {
                auto p = legacy (0.002f, 0.25f, 0.0f, 0.2f, 1.0f, 0.0f, 600.0f, 4000.0f, 1.2f, 0.004f);
                p.osc2Wave = static_cast<float> (Wave::square);
                p.filterDecay = 0.12f; p.filterRelease = 0.12f;
                list.push_back ({ "pluck", "Pluck", "keys", "Short and bright: the filter snaps shut after each note.", p });
            }
            {
                auto p = legacy (0.01f, 0.4f, 0.85f, 0.4f, 0.8f, 0.0f, 4000.0f, 1500.0f, 0.7f, 0.0f);
                p.osc2Semi = 12.0f; p.osc2Level = 0.2f;
                p.unison = 7.0f; p.unisonDetune = 30.0f; p.unisonSpread = 0.9f; p.level = 0.8f;
                list.push_back ({ "supersaw", "Supersaw", "lead", "Seven detuned saw voices spread wide, for big chords and leads.", p });
            }
            {
                auto p = legacy (0.003f, 0.5f, 0.6f, 0.15f, 0.9f, 0.2f, 450.0f, 300.0f, 0.9f, 0.0f);
                p.osc1Fine = 9.0f; p.osc2Fine = -9.0f;
                p.lfoTarget = static_cast<float> (LfoTarget::cutoff); p.lfoRate = 0.25f; p.lfoDepth = 0.25f;
                list.push_back ({ "reese", "Reese bass", "bass", "Two saws a little apart, slowly moving: a dark, growling bass.", p });
            }
            {
                auto p = legacy (0.003f, 0.3f, 0.9f, 0.1f, 0.9f, 0.3f, 300.0f, 0.0f, 2.5f, 0.0f);
                p.osc2Wave = static_cast<float> (Wave::square); p.osc2Semi = -12.0f;
                p.lfoTarget = static_cast<float> (LfoTarget::cutoff); p.lfoRate = 2.0f; p.lfoDepth = 0.8f;
                list.push_back ({ "wobble", "Wobble bass", "bass", "The LFO opens and closes the filter twice a second.", p });
            }
            {
                auto p = legacy (0.35f, 0.8f, 0.9f, 0.8f, 0.8f, 0.0f, 2500.0f, 600.0f, 0.7f, 0.0f);
                p.osc1Fine = 6.0f; p.osc2Fine = -6.0f;
                p.unison = 3.0f; p.unisonDetune = 12.0f; p.unisonSpread = 0.7f;
                p.lfoTarget = static_cast<float> (LfoTarget::pitch); p.lfoRate = 5.0f; p.lfoDepth = 0.05f;
                list.push_back ({ "strings", "Strings", "pad", "A slow saw ensemble with a touch of vibrato.", p });
            }
            {
                auto p = legacy (0.04f, 0.3f, 0.85f, 0.2f, 0.9f, 0.0f, 600.0f, 3000.0f, 0.8f, 0.0f);
                p.osc1Fine = 4.0f; p.osc2Fine = -4.0f;
                p.filterAttack = 0.08f; p.filterDecay = 0.5f; p.filterSustain = 0.4f; p.filterRelease = 0.3f;
                list.push_back ({ "brass", "Brass", "lead", "The filter opens a moment after the note starts, like a horn.", p });
            }
            {
                auto p = legacy (0.001f, 1.5f, 0.0f, 1.2f, 0.0f, 0.0f, 12000.0f, 0.0f, 0.7f, 0.0f);
                p.osc1Wave = static_cast<float> (Wave::sine); p.osc1Level = 0.7f;
                p.osc2Wave = static_cast<float> (Wave::sine); p.osc2Semi = 19.0f; p.osc2Level = 0.3f;
                list.push_back ({ "bell", "Bell", "keys", "Two sines an octave and a fifth apart that ring out.", p });
            }
            {
                auto p = legacy (0.01f, 0.3f, 0.8f, 0.2f, 0.0f, 0.0f, 2500.0f, 1500.0f, 1.0f, 0.0f);
                p.osc1Wave = static_cast<float> (Wave::square); p.osc1Level = 0.6f; p.osc2Level = 0.0f; p.pulseWidth = 0.35f;
                p.lfoTarget = static_cast<float> (LfoTarget::pitch); p.lfoRate = 5.5f; p.lfoDepth = 0.06f;
                p.glide = 0.05f;
                list.push_back ({ "softLead", "Soft lead", "lead", "A hollow square lead with vibrato and a short glide.", p });
            }
            for (auto& preset : list)
                clamp (preset.patch);
            return list;
        }

        int index (float v, int count) noexcept { return std::clamp (static_cast<int> (std::lround (v)), 0, count - 1); }
    }

    Wave Patch::wave1() const noexcept { return static_cast<Wave> (index (osc1Wave, 5)); }
    Wave Patch::wave2() const noexcept { return static_cast<Wave> (index (osc2Wave, 5)); }
    FilterMode Patch::filter() const noexcept { return static_cast<FilterMode> (index (filterMode, 3)); }
    LfoWave Patch::lfoShape() const noexcept { return static_cast<LfoWave> (index (lfoWave, 4)); }
    LfoTarget Patch::lfoGoesTo() const noexcept { return static_cast<LfoTarget> (index (lfoTarget, 5)); }
    int Patch::voices() const noexcept { return std::clamp (static_cast<int> (std::lround (unison)), 1, maxUnison); }

    std::span<const Param> params() noexcept { return table; }

    const Param* findParam (std::string_view id) noexcept
    {
        for (const auto& p : params())
            if (id == p.id)
                return &p;
        return nullptr;
    }

    float get (const Patch& patch, const Param& p) noexcept { return patch.*(p.field); }

    void set (Patch& patch, const Param& p, float value) noexcept
    {
        if (! std::isfinite (value))
            return;
        value = std::clamp (value, p.min, p.max);
        if (p.kind != ParamKind::knob)
            value = std::round (value);
        patch.*(p.field) = value;
    }

    void clamp (Patch& patch) noexcept
    {
        for (const auto& p : params())
            set (patch, p, get (patch, p));
    }

    std::span<const Preset> presets() noexcept
    {
        static const std::vector<Preset> list = makePresets();
        return list;
    }

    const Preset* findPreset (std::string_view id) noexcept
    {
        for (const auto& p : presets())
            if (id == p.id)
                return &p;
        return nullptr;
    }

    Patch presetPatch (std::string_view id) noexcept
    {
        if (const auto* p = findPreset (id))
            return p->patch;
        return findPreset ("keys")->patch;
    }
}
