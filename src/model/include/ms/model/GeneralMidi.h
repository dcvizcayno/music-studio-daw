#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

/** General MIDI names: the 128 standard programs in 16 families of 8, the percussion key
    map, and the common GS drum kits. Used by the General MIDI instruments (a SoundFont,
    ADR-0022), MIDI import, the co-producer and the piano roll's drum names. */
namespace ms::model::gm
{
    inline constexpr int drumBank = 128;   ///< SoundFont bank of the drum kits

    /** "Acoustic Grand Piano" for 0 ... "Gunshot" for 127. Empty outside 0..127. */
    [[nodiscard]] std::string_view programName (int program) noexcept;
    /** "Piano", "Chromatic Percussion", ... "Sound Effects" for 0..15. */
    [[nodiscard]] std::string_view familyName (int family) noexcept;
    [[nodiscard]] inline int familyOf (int program) noexcept { return program / 8; }

    /** "Acoustic Bass Drum" for 35 ... "Open Triangle" for 81; empty for other keys. */
    [[nodiscard]] std::string_view drumName (int key) noexcept;

    struct Kit
    {
        int program;
        std::string_view name;
    };
    /** Standard, Room, Power, Electronic, TR-808, Jazz, Brush, Orchestra, SFX. */
    [[nodiscard]] const std::vector<Kit>& kits();
    /** The kit's name, or "Drum kit N" for one the list does not know. */
    [[nodiscard]] std::string kitName (int program);

    /** Finds a program by name, ignoring case and spaces; also accepts a few common
        words ("piano", "strings", "bass"). For the co-producer. */
    [[nodiscard]] std::optional<int> findProgram (std::string_view name);

    /** A short, friendly instrument name for a program or kit ("Grand piano" style is
        left to the caller; this is the GM name, or the kit name for bank 128). */
    [[nodiscard]] std::string soundName (int bank, int program);
}
