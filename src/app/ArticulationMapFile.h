#pragma once

#include <ms/model/Articulations.h>

#include <juce_core/juce_core.h>

#include <map>
#include <optional>
#include <string>

/** Articulation map files (ADR-0106) in the owner's articulation_map.json schema: schemaVersion,
    instrument, groups {id, exclusive}, articulations {canonicalId, label, group, color,
    remoteTrigger, timingOffsetMs, midi2AttributeId, fallbackCanonicalId, activationSequence,
    offSequence, modifiers {channel, velocityScale, lengthPercent}}. Sequence steps are
    {type "cc", cc, value}, {type "note", pitch (name like "C-1" or number), velocity} or
    {type "program", program}. Songs keep an instrument's map in the same shape. */
namespace ms::app::articulationMaps
{
    /** Reads a map. Steps or entries that cannot be read are left out and listed in `problems`,
        one line each; nullopt (with a line) when the text is not a map at all. */
    [[nodiscard]] std::optional<model::articulation::Map> fromVar (const juce::var&, juce::StringArray& problems);
    [[nodiscard]] std::optional<model::articulation::Map> parse (const juce::String& json, juce::StringArray& problems);

    [[nodiscard]] juce::var toVar (const model::articulation::Map&);
    [[nodiscard]] juce::String toJson (const model::articulation::Map&);

    /** Adds the map's own fallbacks to `learnt` (a song's articulationFallbacks), keeping ones
        already there, so a later map that lacks an id can still find a stand-in. */
    void learnFallbacks (const model::articulation::Map&, std::map<std::string, std::string>& learnt);
}
