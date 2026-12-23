#pragma once

#include <ms/model/Roles.h>
#include <ms/model/SampleLibrary.h>

#include <span>
#include <string_view>

/** Instrument icons (ADR-0097): which of the owner's 48 line icons stands for a track, mixer
    channel, rack channel or sample, and which family colours it. Pure lookup; the app draws the
    SVGs. A part that matches nothing keeps its plain colour dot. */
namespace ms::model::icons
{
    /** Instrument families. Each is drawn in one content colour of the look, so icons of one
        family read as a group and keep 3:1 against the panel in every look. */
    enum class Family { vocals, drums, guitars, keys, synths, bass, strings, brass, winds };

    struct Icon
    {
        std::string_view id;          ///< file name without .svg, e.g. "acoustic-guitar"; empty = none
        Family family = Family::keys;
        std::string_view name;        ///< shown in tooltips and the icon gallery

        [[nodiscard]] bool valid() const noexcept { return ! id.empty(); }
    };

    /** Every icon, in gallery order (by family, then name). */
    [[nodiscard]] std::span<const Icon> all() noexcept;
    [[nodiscard]] Icon find (std::string_view id) noexcept;
    [[nodiscard]] const char* familyName (Family) noexcept;

    /** From a track, channel or instrument name ("Rap vox", "Uke", "Hi hat 2"); none when unsure. */
    [[nodiscard]] Icon forName (std::string_view name) noexcept;
    [[nodiscard]] Icon forRole (roles::Role) noexcept;
    [[nodiscard]] Icon forSampleCategory (samples::Category) noexcept;

    /** A name first (it is more specific: "Ukulele" beats the role "acoustic guitar"), then the role. */
    [[nodiscard]] Icon forPart (std::string_view name, roles::Role) noexcept;
    /** Mixer channel `channel` (1..): its name, then its role as roles::channelRole works it out. */
    [[nodiscard]] Icon forChannel (const Project&, int channel);
    /** A track: its name, then the mixer channel it plays through. */
    [[nodiscard]] Icon forTrack (const Project&, const Track&);
    /** A rack instrument: its name, then the role its sound suggests. */
    [[nodiscard]] Icon forInstrument (const Instrument&, RoleRules = RoleRules::original);
}
