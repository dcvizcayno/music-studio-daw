#pragma once

#include "Project.h"

#include <string>
#include <vector>

/** Built-in kick and snare styles (ADR-0095). A style is the `preset` of a kick or snare instrument;
    the drum voice reads its numbers from here. "standard" (and any unknown id, so older songs) is the
    original sound, sample for sample. */
namespace ms::model::drums
{
    struct Style
    {
        const char* id;
        const char* name;
        const char* description;
    };

    /** The kick or snare styles, "standard" first; empty for other kinds. */
    [[nodiscard]] const std::vector<Style>& stylesFor (InstrumentKind);
    /** The style with that id for that kind, or nullptr. */
    [[nodiscard]] const Style* findStyle (InstrumentKind, const std::string& id);
    /** True when the kind has styles: kick, snare, the hats (pedal, shaker; ride, crash) and the tom
        (high, low, conga, cowbell, clave). */
    [[nodiscard]] inline bool hasStyles (InstrumentKind k) noexcept
    {
        return k == InstrumentKind::kick || k == InstrumentKind::snare || k == InstrumentKind::hat
            || k == InstrumentKind::openHat || k == InstrumentKind::tom;
    }

    /** A kick: a sine that sweeps from baseHz + sweepHz down to baseHz, a noise click, soft drive. */
    struct KickVoice
    {
        float baseHz = 48.0f, sweepHz = 120.0f, sweepRate = 32.0f;   ///< pitch envelope (rate per second)
        float decay = 6.5f;                                           ///< body decay rate per second
        float click = 0.3f, clickRate = 400.0f;                       ///< noise click level and decay
        float drive = 1.6f, level = 0.9f;
        float length = 0.9f;                                          ///< seconds until the voice stops
    };

    /** A snare: a tone plus band-passed noise, optionally a clap-like burst layer. */
    struct SnareVoice
    {
        float toneHz = 190.0f, toneDecay = 22.0f, toneLevel = 0.45f;
        float noiseHz = 1800.0f, noiseQ = 0.7f, noiseDecay = 13.0f;
        float highMix = 0.6f, bandMix = 0.5f, noiseLevel = 0.9f;
        float noiseAttack = 0.0f;                                     ///< seconds of fade-in (brushes)
        float clapLayer = 0.0f;                                       ///< level of three quick bursts
        float length = 0.5f;
    };

    /** A hat or cymbal: noise through two high-passes. */
    struct HatVoice
    {
        float filterAHz = 7500.0f, filterAQ = 0.8f, filterBHz = 11000.0f, filterBQ = 0.7f;
        float rate = 38.0f;          ///< decay per second
        float level = 0.55f;
        float attack = 0.0f;         ///< seconds of fade-in (shakers)
        float bellHz = 0.0f, bell = 0.0f;   ///< a ride's bell tone
        float length = 0.25f;
    };

    /** A tom-like tone: a sine (or two squares for a cowbell) with a pitch drop. */
    struct TomVoice
    {
        float baseHz = 95.0f, sweepHz = 60.0f, sweepRate = 18.0f;
        float decay = 9.0f, level = 0.8f, length = 0.7f;
        float secondHz = 0.0f;       ///< > 0: two square waves at baseHz and secondHz (cowbell)
        float slap = 0.0f;           ///< a short noise slap on top (conga)
    };

    [[nodiscard]] KickVoice kickVoice (const std::string& styleId);
    /** `kind` is hat or openHat: they start from different decays. */
    [[nodiscard]] HatVoice hatVoice (InstrumentKind kind, const std::string& styleId);
    [[nodiscard]] TomVoice tomVoice (const std::string& styleId);
    [[nodiscard]] SnareVoice snareVoice (const std::string& styleId);
}
