#pragma once

#include "ViewUtils.h"

#include <optional>

namespace ms::app::instrumentpicker
{
    /** The instrument choices shared by the rack's "Instrument" button and the arrangement's
        "Instrument track" menu (ADR-0062). A choice is a spec string:
        "kick" ... "tom"            a built-in drum voice
        "synth:bass|keys|lead|pad"  the built-in synth with a preset
        "gm:<bank>:<program>"       a General MIDI sound or drum kit
        "plugin:<path>"             a plugin instrument file
        "sample:<path>"             a sampler channel playing an audio file (ADR-0065)
        "mr:<familyId>"             a native Mr Instrument from the 65-lead collection (ADR-0207)
        "drummer:<kit>"             Mr Drummer, the pad instrument, with a starter kit (ADR-0226)
        "rack:<id>"                 an instrument already in the rack (only when `withRack`)
        "browse"                    ask for a plugin file first (resolve() turns it into "plugin:")
        "browseSample"              ask for an audio file first (resolve() turns it into "sample:") */

    /** Number of menu ids addItems() may use from `firstId`. */
    inline constexpr int idCount = 2400;

    /** Adds the choices to `menu`: General MIDI sounds, built-in drums and synths, scanned plugin
        instruments, a plugin file, and (with `withRack`) the instruments already in the rack. */
    void addItems (juce::PopupMenu& menu, Studio&, int firstId, bool withRack);

    /** The spec for a menu result from addItems(), or empty when it is not one of them. */
    [[nodiscard]] juce::String specFor (int menuResult, Studio&, int firstId, bool withRack);

    /** Calls `done` with the final spec: "browse" and "browseSample" open a file chooser first
        (nothing is called when it is cancelled); every other spec is passed straight on. */
    void resolve (const juce::String& spec, std::function<void (juce::String)> done);

    /** Shows the choices as a menu at `target` and calls `done` with the resolved spec. */
    void show (juce::Component* target, Studio&, bool withRack, std::function<void (juce::String)> done);

    /** Adds the instrument a spec names to the rack (or finds it, for "rack:<id>") and returns
        its id, or invalidId. Sets a status message when a plugin or the General MIDI sounds
        cannot load. Takes no undo checkpoint: the caller owns the undo step. */
    model::Id addFromSpec (Studio&, const juce::String& spec);

    /** What addFromSpec would add, without touching the song (ADR-0204 destination check):
        kind, preset, General MIDI bank/program and a display name. Nothing for "rack:", "browse". */
    [[nodiscard]] std::optional<model::Instrument> probe (const juce::String& spec);
}
