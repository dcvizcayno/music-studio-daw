#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ms::dsp
{
    /** Monitor-only device translation profile (ADR-0200).
        All numeric ranges and quantizations match the Mr Translate v5.1 specification. */
    struct TranslateProfile
    {
        float lowCutHz = 20.0f;       ///< 20..550 Hz, step 1 Hz (<= 20 Hz = Off / bypassed)
        float highCutHz = 20000.0f;   ///< 3000..20000 Hz, step 10 Hz (>= 20000 Hz = Off / bypassed)
        float widthPct = 100.0f;      ///< 0..150 %, step 1 %
        bool mono = false;            ///< forces L+R mono fold while remembering widthPct
        float bassDb = 0.0f;          ///< -12..+12 dB, step 0.1 dB (150 Hz low shelf)
        float presenceDb = 0.0f;      ///< -9..+9 dB, step 0.1 dB (2.4 kHz bell, Q 0.82)
        float airDb = 0.0f;           ///< -12..+12 dB, step 0.1 dB (7.4 kHz high shelf)
        float levelDb = 0.0f;         ///< -18..+6 dB, step 0.1 dB (applied after Match)
        bool matchLevels = true;      ///< weighted level compensation (clamped +/-12 dB)

        bool operator== (const TranslateProfile&) const noexcept = default;
    };

    /** Stable identifiers for the 6 primary device tiles + 2 extra factory presets (8 total). */
    enum class TranslateFactoryId : std::uint8_t
    {
        fullRange = 0,
        phone,
        laptop,
        monoRadio,
        earbuds,
        car,
        smallPhone,
        monoCompatibility
    };

    inline constexpr std::size_t translateTileCount = 6;
    inline constexpr std::size_t translateFactoryPresetCount = 8;

    struct TranslateFactoryPreset
    {
        TranslateFactoryId id = TranslateFactoryId::fullRange;
        const char* key = "full_range";
        const char* name = "Full range";
        const char* prompt = "";
        bool isPrimaryTile = false;
        TranslateProfile profile {};
    };

    /** Returns the 8 immutable factory presets in canonical order (first 6 are the primary tiles). */
    [[nodiscard]] const std::array<TranslateFactoryPreset, translateFactoryPresetCount>& translateFactoryPresets() noexcept;

    /** Finds a factory preset by stable string key, or nullptr if unknown. */
    [[nodiscard]] const TranslateFactoryPreset* findTranslateFactoryPreset (std::string_view key) noexcept;

    /** Returns the factory preset for a given enum ID. */
    [[nodiscard]] const TranslateFactoryPreset& translateFactoryPreset (TranslateFactoryId id) noexcept;

    /** Clamps, replaces non-finite inputs, and snaps to the specification's display/storage steps. */
    [[nodiscard]] TranslateProfile sanitizeTranslateProfile (TranslateProfile p) noexcept;

    /** True when the 7 tone/width/mono fields match the preset (ignoring user Level and Match). */
    [[nodiscard]] bool translateToneMatches (const TranslateProfile& a, const TranslateProfile& b) noexcept;

    /** Normalized biquad coefficients (a0 = 1) shared between audio processing and Response plot. */
    struct TranslateBiquadCoeffs
    {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
    };

    /** Exact 5-stage cascaded filter chain:
        0 = 2nd-order HPF (Q = 0.7071, off when lowCutHz <= 20)
        1 = 2nd-order LPF (Q = 0.7071, off when highCutHz >= 20000)
        2 = 150 Hz Low Shelf (off when |bassDb| < 0.001)
        3 = 2400 Hz Peaking Bell, Q = 0.82 (off when |presenceDb| < 0.001)
        4 = 7400 Hz High Shelf (off when |airDb| < 0.001) */
    struct TranslateFilterChain
    {
        std::array<TranslateBiquadCoeffs, 5> stages {};
        std::array<bool, 5> active { false, false, false, false, false };
    };

    [[nodiscard]] TranslateFilterChain computeTranslateFilterChain (const TranslateProfile& profile, double sampleRate) noexcept;

    /** Evaluates the exact discrete-time transfer function magnitude in dB at `freqHz`
        from the exact coefficients used by TranslateMonitor. */
    [[nodiscard]] double evaluateTranslateResponseDb (const TranslateFilterChain& chain, double freqHz, double sampleRate) noexcept;

    [[nodiscard]] double evaluateTranslateResponseDb (const TranslateProfile& profile, double freqHz, double sampleRate) noexcept;
}
