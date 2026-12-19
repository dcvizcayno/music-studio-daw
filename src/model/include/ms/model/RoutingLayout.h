#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ms::model
{
    class Project;
    struct MixGraph;

    enum class RoutingLabelMode
    {
        autoSmart = 0,
        always = 1,
        onFocus = 2
    };

    [[nodiscard]] inline const char* routingLabelModeName (RoutingLabelMode m) noexcept
    {
        switch (m)
        {
            case RoutingLabelMode::autoSmart: return "auto";
            case RoutingLabelMode::always:    return "always";
            case RoutingLabelMode::onFocus:   return "focus";
        }
        return "auto";
    }

    [[nodiscard]] inline RoutingLabelMode routingLabelModeFromName (const std::string& s) noexcept
    {
        if (s == "always") return RoutingLabelMode::always;
        if (s == "focus" || s == "onFocus") return RoutingLabelMode::onFocus;
        return RoutingLabelMode::autoSmart;
    }

    enum class RoutingRoleFamily
    {
        vocals = 0,
        guitars = 1,
        bass = 2,
        drums = 3,
        keysSynths = 4,
        orchestral = 5,
        fxReturns = 6,
        other = 7
    };

    [[nodiscard]] const char* roleFamilyId (RoutingRoleFamily) noexcept;
    [[nodiscard]] const char* roleFamilyName (RoutingRoleFamily) noexcept;
    [[nodiscard]] RoutingRoleFamily roleFamilyFromId (const std::string& id) noexcept;

    /** Maps a channel's explicit or inferred role (model::roles::channelRole) to one of the 8
        routing visual families without mutating MixerChannel::role. */
    [[nodiscard]] RoutingRoleFamily roleFamilyFor (const Project& song, int channel) noexcept;

    /** Per-channel visual layout metadata stored on MixerChannel (travels across channel deletion/undo;
        excluded from audio comparisons and .mschannel sound presets). */
    struct RoutingChannelLayout
    {
        [[nodiscard]] bool operator== (const RoutingChannelLayout&) const = default;
        std::uint64_t layoutKey = 0;   ///< stable non-zero visual identity (freshly allocated on duplicate)
        bool placed = false;           ///< true when x/y holds an explicit finite world coordinate (may be negative)
        float x = 0.0f;
        float y = 0.0f;
        bool manualPin = false;        ///< explicitly positioned by user
        bool locked = false;           ///< pinned against Arrange and rack drags
        std::string visualGroupId;     ///< empty = Auto role family; non-empty = manual visual group ID

        [[nodiscard]] bool isDefault() const noexcept
        {
            return layoutKey == 0 && ! placed && ! manualPin && ! locked && visualGroupId.empty();
        }
    };

    /** Movable output destination layout (Master = "master" / pair 0; hardware pair k >= 2 = "pair:k"). */
    struct RoutingDestinationLayout
    {
        [[nodiscard]] bool operator== (const RoutingDestinationLayout&) const = default;
        std::string id;                ///< "master" or "pair:2", "pair:3", ...
        int pairIndex = 0;             ///< 0 = Master (1/2), 2..32 = device output pair
        bool placed = false;
        bool attached = true;          ///< attached to output rack (moves with rack header)
        float x = 0.0f;
        float y = 0.0f;
        bool locked = false;
    };

    /** Manual visual group (strictly visual: never creates a bus, mixer strip, send, or role write). */
    struct RoutingVisualGroup
    {
        [[nodiscard]] bool operator== (const RoutingVisualGroup&) const = default;
        std::string id;
        std::string name;
        bool isAutoFamily = false;
        RoutingRoleFamily family = RoutingRoleFamily::other;
        std::vector<std::uint64_t> memberKeys;
        float x = 0.0f;
        float y = 0.0f;
        bool collapsed = false;
        bool locked = false;
    };

    /** Optional versioned Routing workspace view & layout state stored per song. */
    struct RoutingViewState
    {
        [[nodiscard]] bool operator== (const RoutingViewState&) const = default;
        int version = 1;
        bool matrixMode = false;
        RoutingLabelMode labelMode = RoutingLabelMode::autoSmart;
        bool groupByRole = false;
        bool maximizedRequested = false;
        bool hasSavedCamera = false;
        float zoom = 1.0f;
        float centerX = 0.0f;
        float centerY = 0.0f;
        int matrixScrollX = 0;
        int matrixScrollY = 0;
        bool rackPlaced = false;
        float rackX = 0.0f;
        float rackY = 0.0f;
        bool rackLocked = false;
        std::vector<RoutingDestinationLayout> destinations;
        std::vector<RoutingVisualGroup> groups;

        [[nodiscard]] bool isDefault() const noexcept
        {
            return ! matrixMode && labelMode == RoutingLabelMode::autoSmart && ! groupByRole
                && ! maximizedRequested && ! hasSavedCamera && ! rackPlaced && ! rackLocked
                && destinations.empty() && groups.empty();
        }
    };

    /** Ensures every mixer channel has a unique non-zero layoutKey and migrates legacy graphX/graphY >= 0
        into RoutingChannelLayout when not already explicitly placed. */
    void ensureRoutingLayoutKeys (Project& song);

    /** Finds or creates destination layout metadata for Master (pairIndex = 0) or device pair k >= 2. */
    [[nodiscard]] RoutingDestinationLayout* findDestinationLayout (RoutingViewState& state, int pairIndex) noexcept;
    [[nodiscard]] const RoutingDestinationLayout* findDestinationLayout (const RoutingViewState& state, int pairIndex) noexcept;
    [[nodiscard]] RoutingDestinationLayout& ensureDestinationLayout (RoutingViewState& state, int pairIndex);

    /** Sanitizes finite coordinates, deduplicates group/destination IDs, and prunes stale member references
        without discarding valid audio routing. */
    void sanitizeRoutingLayout (Project& song);

    /** Width-aware deterministic auto-arrange using available viewport dimensions.
        Respects locked nodes (`respectLocks = true`), avoids overlaps with locked cards, keeps feeders
        left of buses where feasible, groups by role family when enabled, and reserves space for the
        output rack on the right. Returns the count of locked cards preserved in place. */
    struct ArrangeOptions
    {
        float viewportWidth = 1600.0f;
        float viewportHeight = 680.0f;
        float nodeWidth = 168.0f;
        float nodeHeight = 62.0f;
        float columnGap = 224.0f;
        float rowGap = 82.0f;
        float margin = 48.0f;
        bool respectLocks = true;
        bool groupByRole = false;
        std::vector<int> devicePairs;   ///< hardware output pairs >= 2 currently shown
    };

    struct ArrangeResult
    {
        int arrangedNodes = 0;
        int preservedLocks = 0;
        int spreadColumns = 0;
        bool lockConstrained = false;
    };

    [[nodiscard]] ArrangeResult arrangeRoutingLayout (Project& song, const ArrangeOptions& options);

    /** Resets node & destination coordinates and locks while preserving Mixer roles, audio routes,
        and manually named visual groups (only clearing positions/pins/locks). */
    void resetRoutingPositions (Project& song);

    /** Copies ONLY visual routing layout metadata from `src` onto `dst` (matching channels by layoutKey
        or index), leaving all audio routing, sends, effects, tracks, patterns and clips untouched. */
    void copyRoutingLayoutOnly (const Project& src, Project& dst, bool preserveCamera = false);

    /** Returns true when two projects have identical routing layout metadata (channel layouts + view state). */
    [[nodiscard]] bool routingLayoutsEqual (const Project& a, const Project& b) noexcept;

    /** Returns true if `a` and `b` have identical audio state and differ only in routing layout metadata. */
    [[nodiscard]] bool differsOnlyInRoutingLayout (const Project& a, const Project& b);

    /** Precomputed O(1) reachability table for fast zero-copy Matrix & Graph cycle checks. */
    struct RoutingReachability
    {
        int numChannels = 0;
        std::vector<std::uint8_t> reachesMatrix;   ///< [a * n + b] == 1 if b is reachable from a

        void build (const Project& song, const MixGraph& graph);
        [[nodiscard]] bool reaches (int from, int to) const noexcept;
        [[nodiscard]] bool wouldCreateCycle (int from, int to) const noexcept { return from == to || reaches (to, from); }
        [[nodiscard]] bool canOutputTo (int from, int to) const noexcept
        {
            if (from <= 0 || from >= numChannels || to < 0 || to >= numChannels || from == to)
                return false;
            return to == 0 || ! reaches (to, from);
        }
        [[nodiscard]] bool canSendTo (const Project& song, int from, int to) const noexcept;
    };
}
