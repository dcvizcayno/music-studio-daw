#include <ms/dsp/BuiltInPresets.h>

#include <algorithm>

namespace ms::dsp
{
    namespace
    {
        // Our own starting points (ADR-0101), from the owner's preset sheet, under generic names.
        // Missing parameters keep their defaults. pairWith names the preset that follows in a pair.
        const std::vector<BuiltInPreset> fetPresets {
            { "vocalLeadCatch", "Lead vocal catch", "Vocals",
              "Grabs the loudest syllables before the leveler. Aim for 3 to 5 dB of reduction.",
              "vocalLeadLevel", { { "input", 5.5f }, { "output", -3.5f }, { "attack", 3.0f }, { "release", 6.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 80.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "vocalRapBite", "Rap vocal bite", "Vocals",
              "Fast and forward for spoken and rapped lines. Aim for 5 to 7 dB.",
              "vocalRapLocked", { { "input", 7.0f }, { "output", -4.0f }, { "attack", 2.5f }, { "release", 7.0f }, { "ratio", 8.0f }, { "all", 0.0f }, { "keyCut", 100.0f }, { "colour", 0.55f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "vocalBackingTuck", "Backing vocal tuck", "Vocals",
              "Holds stacked backing vocals steady behind the lead. Aim for about 6 dB.",
              "", { { "input", 7.5f }, { "output", -4.25f }, { "attack", 5.5f }, { "release", 5.5f }, { "ratio", 8.0f }, { "all", 0.0f }, { "keyCut", 120.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "bassPunch", "Bass punch", "Bass",
              "Keeps the note fronts and evens the bass line. Aim for 3 to 5 dB.",
              "bassSmoothLevel", { { "input", 5.5f }, { "output", -3.5f }, { "attack", 3.0f }, { "release", 5.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 60.0f }, { "colour", 0.55f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "acousticPick", "Acoustic pick control", "Guitar",
              "Softens sharp pick attacks on acoustic guitar. Aim for 2 to 4 dB.",
              "acousticShimmer", { { "input", 4.0f }, { "output", -2.5f }, { "attack", 2.5f }, { "release", 6.0f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 100.0f }, { "colour", 0.15f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "electricTighten", "Electric tighten", "Guitar",
              "Tightens a driven electric part. Aim for 2 to 4 dB.",
              "electricPresence", { { "input", 4.0f }, { "output", -2.5f }, { "attack", 3.5f }, { "release", 5.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 90.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "keysPeakTame", "Piano peak tame", "Keys",
              "Catches hard piano hits and leaves the rest alone. Aim for 2 to 3 dB.",
              "keysGentle", { { "input", 3.5f }, { "output", -2.25f }, { "attack", 1.5f }, { "release", 6.5f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 80.0f }, { "colour", 0.15f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "drumShellSnap", "Drum shell snap", "Drums",
              "Adds snap to kick, snare and toms. Aim for 4 to 6 dB.",
              "", { { "input", 6.5f }, { "output", -4.0f }, { "attack", 1.5f }, { "release", 7.0f }, { "ratio", 4.0f }, { "all", 0.0f }, { "keyCut", 80.0f }, { "colour", 0.3f }, { "mix", 1.0f }, { "compress", 1.0f } } },
            { "drumBusSmash", "Drum bus smash", "Drums",
              "Every ratio at once, blended in under the dry drums. Aim for about 10 dB on the wet side.",
              "drumBusGlue", { { "input", 8.5f }, { "output", -3.5f }, { "attack", 1.0f }, { "release", 7.0f }, { "ratio", 20.0f }, { "all", 1.0f }, { "keyCut", 120.0f }, { "colour", 0.55f }, { "mix", 0.3f }, { "compress", 1.0f } } },
            { "ampColourOnly", "Amp colour only", "Colour",
              "No compression, just the warmth of the amp stage. Turn Colour up for more.",
              "", { { "input", 6.0f }, { "output", -6.0f }, { "colour", 0.6f }, { "compress", 0.0f } } },
        };

        const std::vector<BuiltInPreset> optoPresets {
            { "vocalLeadLevel", "Lead vocal level", "Vocals",
              "Smooth, slow levelling after the FET catch. Aim for 2 to 4 dB.",
              "", { { "peakReduction", 40.0f }, { "gain", 40.0f }, { "limit", 0.0f }, { "emphasis", 0.15f }, { "keyCut", 80.0f }, { "mix", 1.0f } } },
            { "vocalLeadAlone", "Lead vocal on its own", "Vocals",
              "Does all the levelling when used without the FET. Aim for 4 to 6 dB.",
              "", { { "peakReduction", 50.0f }, { "gain", 45.0f }, { "limit", 0.0f }, { "emphasis", 0.3f }, { "keyCut", 80.0f }, { "mix", 1.0f } } },
            { "vocalRapLocked", "Rap vocal locked", "Vocals",
              "Firm limiting that keeps rapped lines in place. Aim for 4 to 6 dB.",
              "", { { "peakReduction", 55.0f }, { "gain", 48.0f }, { "limit", 1.0f }, { "emphasis", 0.25f }, { "keyCut", 100.0f }, { "mix", 0.9f } } },
            { "vocalBackingStack", "Backing vocal stack", "Vocals",
              "Glues a stack of backing vocals into one sound. Aim for 5 to 7 dB.",
              "", { { "peakReduction", 60.0f }, { "gain", 45.0f }, { "limit", 1.0f }, { "emphasis", 0.0f }, { "keyCut", 100.0f }, { "mix", 1.0f } } },
            { "bassSmoothLevel", "Bass smooth level", "Bass",
              "Evens bass notes after the FET punch. Aim for 2 to 4 dB.",
              "", { { "peakReduction", 42.0f }, { "gain", 45.0f }, { "limit", 0.0f }, { "emphasis", 0.0f }, { "keyCut", 60.0f }, { "mix", 1.0f } } },
            { "acousticShimmer", "Acoustic shimmer", "Guitar",
              "Gentle levelling that lets the strings ring. Aim for 2 to 3 dB.",
              "", { { "peakReduction", 38.0f }, { "gain", 42.0f }, { "limit", 0.0f }, { "emphasis", 0.1f }, { "keyCut", 100.0f }, { "mix", 1.0f } } },
            { "electricPresence", "Electric presence", "Guitar",
              "Holds a guitar part forward in the mix. Aim for 2 to 3 dB.",
              "", { { "peakReduction", 35.0f }, { "gain", 35.0f }, { "limit", 0.0f }, { "emphasis", 0.0f }, { "keyCut", 90.0f }, { "mix", 1.0f } } },
            { "keysGentle", "Keys gentle level", "Keys",
              "Light levelling for piano and keys. Aim for 1 to 3 dB.",
              "", { { "peakReduction", 35.0f }, { "gain", 38.0f }, { "limit", 0.0f }, { "emphasis", 0.0f }, { "keyCut", 80.0f }, { "mix", 1.0f } } },
            { "drumBusGlue", "Drum bus glue", "Drums",
              "Slow glue blended under the dry drums. Aim for 3 to 5 dB on the wet side.",
              "", { { "peakReduction", 65.0f }, { "gain", 45.0f }, { "limit", 0.0f }, { "emphasis", 0.1f }, { "keyCut", 120.0f }, { "mix", 0.35f } } },
            { "tubeColourOnly", "Tube colour only", "Colour",
              "No levelling, just the warmth of the tube stage. Turn Colour up for more.",
              "", { { "peakReduction", 0.0f }, { "gain", 42.0f }, { "colour", 0.6f } } },
        };

        const std::vector<BuiltInPreset> none;
    }

    const std::vector<BuiltInPreset>& builtInPresets (EffectType type)
    {
        switch (type)
        {
            case EffectType::fetCompressor: return fetPresets;
            case EffectType::optoLeveler:   return optoPresets;
            default:                        return none;
        }
    }

    const BuiltInPreset* findBuiltInPreset (std::string_view id, EffectType* typeOut)
    {
        for (auto type : allEffectTypes)
            for (const auto& preset : builtInPresets (type))
                if (preset.id == id)
                {
                    if (typeOut != nullptr)
                        *typeOut = type;
                    return &preset;
                }
        return nullptr;
    }

    std::vector<float> valuesFor (EffectType type, const BuiltInPreset& preset)
    {
        const auto& specs = paramSpecs (type);
        std::vector<float> values;
        values.reserve (specs.size());
        for (const auto& spec : specs)
            values.push_back (spec.defaultValue);
        for (const auto& [id, value] : preset.params)
        {
            const int index = paramIndex (type, id);
            if (index >= 0)
                values[(size_t) index] = std::clamp (value, specs[(size_t) index].min, specs[(size_t) index].max);
        }
        return values;
    }
}
