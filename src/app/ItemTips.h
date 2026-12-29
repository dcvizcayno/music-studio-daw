#pragma once

#include <ms/dsp/Effects.h>

#include <juce_core/juce_core.h>

/** Tooltip text for every instrument and built-in effect the browser and the pickers list (ADR-0227).
    One format: a title, one line on what it is for, and a "Tip:" line on how to start with it. */
namespace ms::app::itemtips
{
    struct Tip
    {
        juce::String title, body;
        [[nodiscard]] bool isEmpty() const { return title.isEmpty() || body.isEmpty(); }
    };

    /** A built-in effect. */
    [[nodiscard]] Tip forEffect (dsp::EffectType);

    /** A built-in instrument by its picker spec: "kick", "kick:808", "synth:bass", "gm:<bank>:<program>",
        "mr:<family>" or "drummer:<kit>". Empty for anything else (a third-party plugin, a sample). */
    [[nodiscard]] Tip forSound (const juce::String& spec);

    /** `tip` as one tooltip string that keeps its title (ui::tooltip::join), or empty. */
    [[nodiscard]] juce::String tooltipText (const Tip&);
}
