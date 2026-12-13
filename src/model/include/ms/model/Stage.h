#pragma once

#include <ms/model/Project.h>

#include <optional>
#include <string>
#include <vector>

/** Stage (ADR-0079): place each mixer channel on a stage seen from the listener. Left to right
    is the pan. Front to back is depth: further back is a little quieter, sends more to a shared
    "Room bus" reverb and loses some top end through the channel EQ's high shelf. Everything a
    placement does is an ordinary mixer setting the person can still change by hand. */
namespace ms::model::stage
{
    struct Placement
    {
        float angle = 0.0f;   ///< -1 (hard left) .. 1 (hard right): the pan
        float depth = 0.0f;   ///< 0 (front, dry, bright) .. 1 (back, roomy, darker)
    };

    /** What a depth sets, relative to the front. */
    inline constexpr float levelPerDepthDb = -6.0f;   ///< at depth 1
    inline constexpr float shelfPerDepthDb = -6.0f;   ///< high shelf gain at depth 1
    inline constexpr float shelfFreqHz = 6000.0f;
    inline constexpr float roomSendFrontDb = -30.0f;  ///< send level at depth 0 ...
    inline constexpr float roomSendBackDb = -6.0f;    ///< ... and at depth 1

    /** Room send level (linear) for a depth. */
    [[nodiscard]] float roomSendLevel (float depth) noexcept;

    /** The channel's place: its pan and its stage depth (0 when never placed). */
    [[nodiscard]] Placement placementOf (const Project&, int channel);
    /** True once the channel has been placed on the stage. */
    [[nodiscard]] bool isPlaced (const Project&, int channel);

    /** Channels that belong on the stage: not the master, not a bus that only collects other
        channels (Room and effects buses), and something plays through them. */
    [[nodiscard]] std::vector<int> stageChannels (const Project&);

    /** The "Room bus" (a bus whose first effect is a reverb), or -1. */
    [[nodiscard]] int roomBus (const Project&);
    /** The Room bus, made when missing. Returns -1 when the mixer is full. */
    int ensureRoomBus (Project&);

    /** Places a channel: sets its pan, changes its fader by the depth difference, sets its
        Room send and its EQ high shelf. Makes the Room bus when the depth needs one. Returns
        false (song unchanged) for the master, a missing channel, or a full mixer. */
    bool place (Project&, int channel, Placement);

    /** A typical place for a role (kick, bass and lead vocal centre front; pads and FX wide
        and back). nullopt for no role. */
    [[nodiscard]] std::optional<Placement> suggestion (const Project&, int channel);

    /** Places every stage channel that has a role at its suggestion, spreading channels with
        the same role left and right. Returns how many were placed. */
    int placeAll (Project&);

    /** Two placed channels sitting almost on top of each other (within 0.12 left-right and
        0.15 front-back), which tends to blur them. Centred pairs are left out: kick, bass,
        snare and lead vocal share the centre on purpose. */
    struct Crowd { int a = 0, b = 0; };
    [[nodiscard]] std::vector<Crowd> crowded (const Project&);

    /** A Stage template (ADR-0094): a named layout kept apart from songs, so one stage can be
        used for many. It stores places by role, not by channel, so it fits any song whose
        channels have roles. Several channels of one role keep their places in mixer order. */
    struct TemplatePlace
    {
        std::string role;   ///< a roles::RoleInfo id
        Placement place;
    };
    struct Template
    {
        std::string name;
        std::vector<TemplatePlace> places;
    };

    /** The song's layout: every placed stage channel that has a role, in mixer order. */
    [[nodiscard]] Template capture (const Project&, std::string name);

    /** The roles' usual places (what Place all by role uses), as a template named "Default". */
    [[nodiscard]] Template defaultTemplate();

    /** Places every stage channel whose role the template has: the first channel of a role takes
        the role's first place, the second its second, and so on; channels past the stored places
        take the last one mirrored left and right. Channels without a role or a place stay. Makes
        the Room bus when needed. Returns how many were placed (0: the song is unchanged). */
    int applyTemplate (Project&, const Template&);
}
