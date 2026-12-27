#pragma once

#include <ms/dsp/StudioEq.h>

#include <string>
#include <string_view>
#include <vector>

/** Built-in Studio EQ presets (ADR-0098): original curves written for a purpose, not copied from any
    product. Each preset lists the bands it moves; applying it starts from the EQ's defaults, so a
    preset always sounds the same whatever was set before. Output level is the user's and is kept. */
namespace ms::dsp::studioEq
{
    enum class PresetBandKind { lowCut, highCut, lowShelf, highShelf, bell, dynamic };

    struct PresetBand
    {
        PresetBandKind kind = PresetBandKind::bell;
        float hz = 1000.0f;
        float db = 0.0f;       ///< gain; for the dynamic band, its range (below 0 dips when loud)
        float q = 1.0f;        ///< bell and dynamic Q; for cuts the slope, 12, 24 or 48 dB per octave
        /** Not stereo, or not always (ADR-0108): the band goes on a free band, in the order listed. */
        Place place = Place::stereo;
        Timing timing = Timing::always;
        /** The dynamic band only: dBFS it starts at, and how fast it moves and lets go (ms). The EQ's defaults. */
        float threshold = -24.0f, attack = 5.0f, release = 120.0f;
        [[nodiscard]] bool needsFreeBand() const noexcept { return place != Place::stereo || timing != Timing::always; }
    };

    struct Preset
    {
        std::string id, name, group, description;
        std::vector<PresetBand> bands;
    };

    /** Every built-in preset, by name. Ids are stable (songs and user files may name them). */
    [[nodiscard]] const std::vector<Preset>& presets();
    [[nodiscard]] const Preset* findPreset (std::string_view id);
    /** The groups in the order the browser shows them. */
    [[nodiscard]] const std::vector<std::string>& presetGroups();

    /** Parameter values in specs() order: the defaults with the preset's bands placed in. Bells take
        bands 2 to 6 from low to high; mid, side, hits and tails bands take free bands 1 to 8 in the
        order listed; the output level is taken from `keepOutputDb`. */
    [[nodiscard]] std::vector<float> valuesFor (const Preset&, float keepOutputDb = 0.0f);
}
