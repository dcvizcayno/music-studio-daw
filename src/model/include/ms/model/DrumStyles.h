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
    /** True when the kind has styles (kick and snare). */
    [[nodiscard]] inline bool hasStyles (InstrumentKind k) noexcept { return k == InstrumentKind::kick || k == InstrumentKind::snare; }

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

    [[nodiscard]] KickVoice kickVoice (const std::string& styleId);
    [[nodiscard]] SnareVoice snareVoice (const std::string& styleId);
}
