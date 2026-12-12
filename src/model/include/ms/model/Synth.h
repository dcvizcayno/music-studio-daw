#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

/** Studio Synth (ADR-0081): the built-in synth's whole sound as numbers, so it can be edited, saved
    with the song and shared by presets. Every setting is a float (choices are stored as their index)
    so the editor, the song file and the presets all walk one table of parameters. The four sounds the
    synth always had (bass, keys, lead, pad) are presets whose numbers reproduce them exactly. */
namespace ms::model::synth
{
    enum class Wave { saw, square, triangle, sine, noise };
    enum class FilterMode { lowPass, highPass, bandPass };
    enum class LfoWave { sine, triangle, square, saw };
    enum class LfoTarget { off, pitch, cutoff, volume, pan };

    inline constexpr int maxUnison = 7;

    struct Patch
    {
        [[nodiscard]] bool operator== (const Patch&) const = default;

        // Two oscillators, a sub an octave down and noise.
        float osc1Wave = 0.0f, osc1Semi = 0.0f, osc1Fine = 0.0f, osc1Level = 0.5f;
        float osc2Wave = 0.0f, osc2Semi = 0.0f, osc2Fine = 0.0f, osc2Level = 0.5f;
        float pulseWidth = 0.5f;           ///< square waves: share of the cycle that is high
        float subLevel = 0.0f, noiseLevel = 0.0f;
        // Unison: copies of both oscillators, detuned and spread across the stereo field.
        float unison = 1.0f, unisonDetune = 0.0f, unisonSpread = 0.5f;
        // Filter, with its own envelope (attack is linear, decay and release fall exponentially
        // with these time constants).
        float filterMode = 0.0f, cutoff = 1400.0f, resonance = 0.75f, envAmount = 2200.0f;
        float keyTrack = 0.0f, velocityToFilter = 1.0f;
        float filterAttack = 0.0f, filterDecay = 1.0f / 6.0f, filterSustain = 0.0f, filterRelease = 1.0f / 6.0f;
        // Volume envelope (linear segments).
        float attack = 0.008f, decay = 0.6f, sustain = 0.45f, release = 0.35f;
        // One LFO for the whole instrument.
        float lfoWave = 0.0f, lfoRate = 4.0f, lfoDepth = 0.0f, lfoTarget = 0.0f;
        float glide = 0.0f;                ///< seconds from the previous note's pitch; 0 = off
        float level = 1.0f;                ///< output gain, 1 = as loud as the original sounds

        [[nodiscard]] Wave wave1() const noexcept;
        [[nodiscard]] Wave wave2() const noexcept;
        [[nodiscard]] FilterMode filter() const noexcept;
        [[nodiscard]] LfoWave lfoShape() const noexcept;
        [[nodiscard]] LfoTarget lfoGoesTo() const noexcept;
        [[nodiscard]] int voices() const noexcept;   ///< unison copies, 1..maxUnison
    };

    enum class ParamKind { knob, choice, steps };

    struct Param
    {
        const char* id;           ///< stored in songs; never changes once released
        const char* name;         ///< UI label
        const char* unit;         ///< "Hz", "s", "st", "ct", "%", "" ...
        float min, max;
        float Patch::*field;
        ParamKind kind = ParamKind::knob;
        bool logarithmic = false;
        std::span<const char* const> choices {};   ///< ParamKind::choice: one name per index
        const char* section = "";                   ///< editor group: "Oscillator 1", "Filter" ...
    };

    /** Every parameter, in editor order. */
    [[nodiscard]] std::span<const Param> params() noexcept;
    [[nodiscard]] const Param* findParam (std::string_view id) noexcept;
    [[nodiscard]] float get (const Patch&, const Param&) noexcept;
    /** Sets a parameter, clamped to its range (and rounded for choices and steps). */
    void set (Patch&, const Param&, float value) noexcept;
    /** Every field inside its range. */
    void clamp (Patch&) noexcept;

    struct Preset
    {
        const char* id;           ///< "keys", "pluck" ...
        const char* name;         ///< "Keys", "Pluck" ...
        const char* legacyBase;   ///< the original sound closest to it, for older versions of the app
        const char* about;        ///< one line for the menu tooltip and the guide
        Patch patch;
    };
    /** The four original sounds first (bass, keys, lead, pad), then the starting points. */
    [[nodiscard]] std::span<const Preset> presets() noexcept;
    [[nodiscard]] const Preset* findPreset (std::string_view id) noexcept;
    /** The patch a preset name stands for; unknown names give keys (as the synth always did). */
    [[nodiscard]] Patch presetPatch (std::string_view id) noexcept;
}
