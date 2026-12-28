#pragma once

#include <juce_core/juce_core.h>
#include <ms/model/Project.h>

// Display and search only. Never serialize these labels or use them for sound selection.
namespace ms::app::instrumentBrand
{
    inline constexpr auto poly = "Mr Poly";
    inline constexpr auto pluck = "Mr Pluck";
    inline constexpr auto drums = "Mr Drums";
    inline constexpr auto drummer = "Mr Drummer";
    inline constexpr auto bank = "Mr SoundBank";
    inline constexpr auto sampler = "Mr Sampler";
    inline constexpr auto collection = "Mr Instruments";

    inline const char* forRack (model::InstrumentKind kind) noexcept
    {
        using K = model::InstrumentKind;
        if (kind == K::synth) return poly;
        if (kind == K::plucked) return pluck;
        if (kind == K::sampler) return sampler;
        if (kind == K::soundfont) return bank;
        if (kind == K::mrInstrument) return collection;
        if (kind == K::drummer) return drummer;
        if (model::isDrum (kind)) return drums;
        return "plugin";
    }

    inline const char* forSound (const juce::String& spec, bool isDrum)
    {
        if (spec.startsWith ("gm:")) return bank;  // Includes GM kits.
        if (spec.startsWith ("synth:")) return poly;
        if (spec.startsWith ("plucked:")) return pluck;
        if (spec.startsWith ("mr:")) return collection;
        if (spec.startsWith ("drummer:")) return drummer;
        return isDrum ? drums : "";
    }

    inline void addSearchTerms (juce::StringArray& fields, const juce::String& family)
    {
        if (family == poly) fields.add ("Studio Synth Built-in synth");
        else if (family == pluck) fields.add ("Modeled Plucked Strings");
        else if (family == drums) fields.add ("Built-in drum voices");
        else if (family == drummer) fields.add ("Pad drum machine MPC pads kit AKAI");
        else if (family.startsWith (bank)) fields.add ("GM General MIDI SoundFont");
        else if (family == sampler) fields.add ("Sampler Playable Instrument Auto-Sampler");
    }
}
