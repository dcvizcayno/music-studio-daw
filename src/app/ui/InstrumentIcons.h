#pragma once

#include "../Theme.h"

#include <ms/model/InstrumentIcons.h>

/** Draws the owner's 48 instrument icons (ADR-0097). The SVGs ship as binary data with their
    colour stripped; each is drawn in its family's content colour from the active look (the band
    tokens, which keep 3:1 against the panel in every look). */
namespace ms::ui
{
    /** The content colour token of an instrument family. */
    [[nodiscard]] const juce::Colour& familyColour (model::icons::Family) noexcept;

    /** Draws `icon` centred in `box` in `colour`. Returns false (and draws nothing) when the icon
        is not valid, so the caller can keep its plain colour dot. */
    bool drawInstrumentIcon (juce::Graphics&, const model::icons::Icon& icon, juce::Rectangle<float> box, juce::Colour colour);
    /** The same in the icon's family colour. */
    bool drawInstrumentIcon (juce::Graphics&, const model::icons::Icon& icon, juce::Rectangle<float> box);
}
