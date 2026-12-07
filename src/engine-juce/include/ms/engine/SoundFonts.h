#pragma once

#include <string>
#include <vector>

/** SoundFont banks for the General MIDI instruments (model::InstrumentKind::soundfont).
    A bank is loaded once per file and shared by every instrument and every player that
    uses it (live playback, export, freeze). */
namespace ms::engine
{
    /** The bank used by instruments that do not name one (the bundled General MIDI set).
        Set once at start-up from the message thread; empty means none is available. */
    void setDefaultSoundFont (const std::string& utf8Path);
    [[nodiscard]] std::string defaultSoundFont();

    struct SoundFontPreset
    {
        int bank = 0, program = 0;
        std::string name;
    };

    /** Every preset of a bank (empty path = the default bank), sorted by bank and program.
        Loads the bank if needed. Empty if it cannot be read. Message thread. */
    [[nodiscard]] std::vector<SoundFontPreset> soundFontPresets (const std::string& utf8Path = {});

    /** True when the bank (empty = default) loads. `error` says why not. Message thread. */
    [[nodiscard]] bool soundFontAvailable (const std::string& utf8Path, std::string& error);
}
