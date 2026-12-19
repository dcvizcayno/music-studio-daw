#include <ms/dsp/TranslateProfiles.h>

#include <algorithm>
#include <cmath>
#include <complex>

namespace ms::dsp
{
    namespace
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kButterworthQ = 0.70710678118654752440;

        float finiteOr (float v, float fallback) noexcept
        {
            return std::isfinite (v) ? v : fallback;
        }

        float snapStep (float v, float step) noexcept
        {
            return std::round (v / step) * step;
        }

        TranslateBiquadCoeffs makeHpf (double freqHz, double q, double sr) noexcept
        {
            const double f = std::clamp (freqHz, 10.0, sr * 0.45);
            const double w0 = 2.0 * kPi * f / sr;
            const double cosW = std::cos (w0);
            const double sinW = std::sin (w0);
            const double alpha = sinW / (2.0 * q);
            const double a0 = 1.0 + alpha;
            return {
                (1.0 + cosW) * 0.5 / a0,
                -(1.0 + cosW) / a0,
                (1.0 + cosW) * 0.5 / a0,
                (-2.0 * cosW) / a0,
                (1.0 - alpha) / a0
            };
        }

        TranslateBiquadCoeffs makeLpf (double freqHz, double q, double sr) noexcept
        {
            const double f = std::clamp (freqHz, 20.0, sr * 0.45);
            const double w0 = 2.0 * kPi * f / sr;
            const double cosW = std::cos (w0);
            const double sinW = std::sin (w0);
            const double alpha = sinW / (2.0 * q);
            const double a0 = 1.0 + alpha;
            return {
                (1.0 - cosW) * 0.5 / a0,
                (1.0 - cosW) / a0,
                (1.0 - cosW) * 0.5 / a0,
                (-2.0 * cosW) / a0,
                (1.0 - alpha) / a0
            };
        }

        TranslateBiquadCoeffs makeLowShelf (double freqHz, double gainDb, double sr) noexcept
        {
            const double f = std::clamp (freqHz, 10.0, sr * 0.45);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = 2.0 * kPi * f / sr;
            const double cosW = std::cos (w0);
            const double sinW = std::sin (w0);
            // Shelf slope S = 1.0 => alpha = sin(w0)/2 * sqrt((A + 1/A)*(1/S - 1) + 2) = sin(w0)/sqrt(2)
            const double alpha = sinW * 0.70710678118654752440;
            const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

            const double b0 = A * ((A + 1.0) - (A - 1.0) * cosW + twoSqrtAAlpha);
            const double b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosW);
            const double b2 = A * ((A + 1.0) - (A - 1.0) * cosW - twoSqrtAAlpha);
            const double a0 = (A + 1.0) + (A - 1.0) * cosW + twoSqrtAAlpha;
            const double a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosW);
            const double a2 = (A + 1.0) + (A - 1.0) * cosW - twoSqrtAAlpha;
            return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
        }

        TranslateBiquadCoeffs makeHighShelf (double freqHz, double gainDb, double sr) noexcept
        {
            const double f = std::clamp (freqHz, 10.0, sr * 0.45);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = 2.0 * kPi * f / sr;
            const double cosW = std::cos (w0);
            const double sinW = std::sin (w0);
            const double alpha = sinW * 0.70710678118654752440;
            const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

            const double b0 = A * ((A + 1.0) + (A - 1.0) * cosW + twoSqrtAAlpha);
            const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW);
            const double b2 = A * ((A + 1.0) + (A - 1.0) * cosW - twoSqrtAAlpha);
            const double a0 = (A + 1.0) - (A - 1.0) * cosW + twoSqrtAAlpha;
            const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW);
            const double a2 = (A + 1.0) - (A - 1.0) * cosW - twoSqrtAAlpha;
            return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
        }

        TranslateBiquadCoeffs makePeak (double freqHz, double q, double gainDb, double sr) noexcept
        {
            const double f = std::clamp (freqHz, 10.0, sr * 0.45);
            const double A = std::pow (10.0, gainDb / 40.0);
            const double w0 = 2.0 * kPi * f / sr;
            const double cosW = std::cos (w0);
            const double sinW = std::sin (w0);
            const double alpha = sinW / (2.0 * q);

            const double b0 = 1.0 + alpha * A;
            const double b1 = -2.0 * cosW;
            const double b2 = 1.0 - alpha * A;
            const double a0 = 1.0 + alpha / A;
            const double a1 = -2.0 * cosW;
            const double a2 = 1.0 - alpha / A;
            return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
        }
    }

    const std::array<TranslateFactoryPreset, translateFactoryPresetCount>& translateFactoryPresets() noexcept
    {
        static const std::array<TranslateFactoryPreset, translateFactoryPresetCount> kPresets {{
            {
                TranslateFactoryId::fullRange,
                "full_range",
                "Full range",
                "Does the vocal sit naturally against the band?",
                true,
                { 20.0f, 20000.0f, 100.0f, false, 0.0f, 0.0f, 0.0f, 0.0f, true }
            },
            {
                TranslateFactoryId::phone,
                "phone",
                "Phone",
                "Can you follow the bass line when the low end drops out?",
                true,
                { 280.0f, 9200.0f, 100.0f, true, -5.0f, 3.5f, -1.5f, 0.0f, true }
            },
            {
                TranslateFactoryId::laptop,
                "laptop",
                "Laptop",
                "Do the words cut through the guitars?",
                true,
                { 145.0f, 13800.0f, 55.0f, false, -3.0f, 2.0f, 1.0f, 0.0f, true }
            },
            {
                TranslateFactoryId::monoRadio,
                "mono_radio",
                "Mono radio",
                "Do harmonies disappear in mono?",
                true,
                { 185.0f, 4800.0f, 100.0f, true, -1.0f, 2.5f, -4.0f, 0.0f, true }
            },
            {
                TranslateFactoryId::earbuds,
                "earbuds",
                "Earbuds",
                "Do consonants or cymbals get harsh?",
                true,
                { 35.0f, 17800.0f, 100.0f, false, 3.0f, 1.5f, 2.0f, 0.0f, true }
            },
            {
                TranslateFactoryId::car,
                "car",
                "Car",
                "Does the kick mask the bass or vocal?",
                true,
                { 38.0f, 15400.0f, 84.0f, false, 5.0f, -1.0f, 1.0f, 0.0f, true }
            },
            {
                TranslateFactoryId::smallPhone,
                "small_phone",
                "Small phone",
                "Is the hook still recognisable?",
                false,
                { 410.0f, 7100.0f, 100.0f, true, -6.0f, 4.0f, -2.0f, 0.0f, true }
            },
            {
                TranslateFactoryId::monoCompatibility,
                "mono_compat",
                "Mono compatibility",
                "Which parts lose level when folded?",
                false,
                { 20.0f, 20000.0f, 100.0f, true, 0.0f, 0.0f, 0.0f, 0.0f, true }
            }
        }};
        return kPresets;
    }

    const TranslateFactoryPreset* findTranslateFactoryPreset (std::string_view key) noexcept
    {
        for (const auto& preset : translateFactoryPresets())
            if (key == preset.key)
                return &preset;
        return nullptr;
    }

    const TranslateFactoryPreset& translateFactoryPreset (TranslateFactoryId id) noexcept
    {
        const auto idx = std::min (static_cast<std::size_t> (id), translateFactoryPresetCount - 1);
        return translateFactoryPresets()[idx];
    }

    TranslateProfile sanitizeTranslateProfile (TranslateProfile p) noexcept
    {
        p.lowCutHz   = std::clamp (snapStep (finiteOr (p.lowCutHz, 20.0f), 1.0f), 20.0f, 550.0f);
        p.highCutHz  = std::clamp (snapStep (finiteOr (p.highCutHz, 20000.0f), 10.0f), 3000.0f, 20000.0f);
        p.widthPct   = std::clamp (snapStep (finiteOr (p.widthPct, 100.0f), 1.0f), 0.0f, 150.0f);
        p.bassDb     = std::clamp (snapStep (finiteOr (p.bassDb, 0.0f), 0.1f), -12.0f, 12.0f);
        p.presenceDb = std::clamp (snapStep (finiteOr (p.presenceDb, 0.0f), 0.1f), -9.0f, 9.0f);
        p.airDb      = std::clamp (snapStep (finiteOr (p.airDb, 0.0f), 0.1f), -12.0f, 12.0f);
        p.levelDb    = std::clamp (snapStep (finiteOr (p.levelDb, 0.0f), 0.1f), -18.0f, 6.0f);
        if (std::abs (p.bassDb) < 0.05f) p.bassDb = 0.0f;
        if (std::abs (p.presenceDb) < 0.05f) p.presenceDb = 0.0f;
        if (std::abs (p.airDb) < 0.05f) p.airDb = 0.0f;
        if (std::abs (p.levelDb) < 0.05f) p.levelDb = 0.0f;
        return p;
    }

    bool translateToneMatches (const TranslateProfile& a, const TranslateProfile& b) noexcept
    {
        return std::abs (a.lowCutHz - b.lowCutHz) < 0.5f
            && std::abs (a.highCutHz - b.highCutHz) < 5.0f
            && std::abs (a.widthPct - b.widthPct) < 0.5f
            && a.mono == b.mono
            && std::abs (a.bassDb - b.bassDb) < 0.05f
            && std::abs (a.presenceDb - b.presenceDb) < 0.05f
            && std::abs (a.airDb - b.airDb) < 0.05f;
    }

    TranslateFilterChain computeTranslateFilterChain (const TranslateProfile& rawProfile, double sampleRate) noexcept
    {
        TranslateFilterChain chain;
        const double sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
        const auto p = sanitizeTranslateProfile (rawProfile);

        if (p.lowCutHz > 20.5f)
        {
            chain.stages[0] = makeHpf (static_cast<double> (p.lowCutHz), kButterworthQ, sr);
            chain.active[0] = true;
        }
        if (p.highCutHz < 19995.0f)
        {
            chain.stages[1] = makeLpf (static_cast<double> (p.highCutHz), kButterworthQ, sr);
            chain.active[1] = true;
        }
        if (std::abs (p.bassDb) >= 0.05f)
        {
            chain.stages[2] = makeLowShelf (150.0, static_cast<double> (p.bassDb), sr);
            chain.active[2] = true;
        }
        if (std::abs (p.presenceDb) >= 0.05f)
        {
            chain.stages[3] = makePeak (2400.0, 0.82, static_cast<double> (p.presenceDb), sr);
            chain.active[3] = true;
        }
        if (std::abs (p.airDb) >= 0.05f)
        {
            chain.stages[4] = makeHighShelf (7400.0, static_cast<double> (p.airDb), sr);
            chain.active[4] = true;
        }
        return chain;
    }

    double evaluateTranslateResponseDb (const TranslateFilterChain& chain, double freqHz, double sampleRate) noexcept
    {
        const double sr = (std::isfinite (sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
        const double f = std::clamp (freqHz, 1.0, sr * 0.499);
        const double w = 2.0 * kPi * f / sr;
        const std::complex<double> z1 (std::cos (-w), std::sin (-w));
        const std::complex<double> z2 = z1 * z1;

        double magSq = 1.0;
        for (std::size_t i = 0; i < chain.stages.size(); ++i)
        {
            if (! chain.active[i])
                continue;
            const auto& c = chain.stages[i];
            const std::complex<double> num = c.b0 + c.b1 * z1 + c.b2 * z2;
            const std::complex<double> den = 1.0 + c.a1 * z1 + c.a2 * z2;
            const double denNorm = std::norm (den);
            if (denNorm > 1.0e-30)
                magSq *= std::norm (num) / denNorm;
        }
        return 10.0 * std::log10 (std::max (magSq, 1.0e-12));
    }

    double evaluateTranslateResponseDb (const TranslateProfile& profile, double freqHz, double sampleRate) noexcept
    {
        return evaluateTranslateResponseDb (computeTranslateFilterChain (profile, sampleRate), freqHz, sampleRate);
    }
}
