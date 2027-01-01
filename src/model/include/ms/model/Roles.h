#pragma once

#include <ms/model/Project.h>

#include <optional>
#include <span>
#include <string>
#include <string_view>

/** Track roles (ADR-0077): what a mixer channel plays in the song (lead vocal, kick, pad ...).
    The guided workflows read it: Stage suggestions, EQ guide zones and clash advice. A channel
    either has a role set by hand (MixerChannel::role) or one guessed from its name and from
    the instruments and tracks that play through it. */
namespace ms::model::roles
{
    enum class Role
    {
        none,
        leadVocal, backingVocal,
        kick, snare, hiHat, toms, cymbals, percussion, drumBus,
        bass, sub,
        piano, keys, organ, pad, synthLead, pluck,
        acousticGuitar, electricGuitar, leadGuitar,
        strings, brass, woodwind,
        fx,
        // Added in ADR-0093 (Review 1 signal chains): more drum pieces and a synth bass.
        openHat, ride, clap, room, synthBass,
        // Added in ADR-0215 (factory routing). Never guessed in a song on the original rules.
        acousticPiano,
        classicalNylon, dreadnoughtSteel, auditoriumGuitar, concertGuitar, parlorGuitar,
        mutedGuitar, electricGuitarS, electricGuitarT,
        violins, cellos, violas,
        trumpets, trombones, saxophones,
        flutes, clarinets, oboes, bassoons,
        // Added in ADR-0231 (percussion chains), with the same rule.
        shaker, tambourine, conga, bongo, snap
    };

    struct RoleInfo
    {
        Role role = Role::none;
        const char* id = "";     ///< saved in songs; never changes once released
        const char* name = "";   ///< shown to the user
        Role parent = Role::none;   ///< the broader role of one added since ADR-0215; none for the first 29
    };

    /** Every role except none, in menu order. */
    [[nodiscard]] std::span<const RoleInfo> all() noexcept;
    [[nodiscard]] const RoleInfo& info (Role) noexcept;
    [[nodiscard]] std::optional<Role> fromId (std::string_view) noexcept;
    /** The broader role: Strings for Violins; a role without a parent gives itself. For readers
        that only need to know the kind of part. */
    [[nodiscard]] Role broadRole (Role) noexcept;

    /** A guess from a name alone ("Lead Vox", "Kick 2", "BGV", "808" ...); none when unsure.
        Pass the song's own rules wherever there is a song (ADR-0215). */
    [[nodiscard]] Role guessFromName (std::string_view name, RoleRules = RoleRules::original) noexcept;
    /** A guess from an instrument: built-in drum voices, synth presets, General MIDI programs. */
    [[nodiscard]] Role guessFromInstrument (const Instrument&, RoleRules = RoleRules::original) noexcept;

    /** The approved role of a catalog entry, by ledger id ("P01", "G054" ...); none for N05 (ADR-0215). */
    [[nodiscard]] std::optional<Role> catalogRoleFor (std::string_view ledgerId);
    /** The approved role of the exact catalog sound an instrument plays; none when it plays something
        else: a plugin, a sample, the user's own SoundFont. */
    [[nodiscard]] std::optional<Role> catalogRole (const Instrument&);

    struct ChannelRole
    {
        Role role = Role::none;
        bool guessed = true;   ///< false when set by hand
    };
    /** The role of mixer channel `channel` (1.. ; the master has none). A role set by hand wins;
        otherwise the song's own roleRules decide. Original: the channel's name, then the
        instruments, then the tracks routed to it. Catalog (ADR-0215): the exact catalog sound, then
        a channel name the user typed, then the kind of instrument, then the tracks. */
    [[nodiscard]] ChannelRole channelRole (const Project&, int channel);
}
