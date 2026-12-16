#pragma once

#include <ms/model/Palette.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ms::model::theme
{
    inline constexpr const char* kThemeFormat = "mr-music-studio.theme";
    inline constexpr const char* kPackFormat = "mr-music-studio.theme-pack";
    inline constexpr const char* kSnapshotFormat = "mr-music-studio.current-look";
    inline constexpr const char* kLegacyReferenceFormat = "Mr Music Studio built-in Looks reference";

    inline constexpr int kSchemaVersion = 1;
    inline constexpr std::size_t kMaxLookBytes = 128u * 1024u;
    inline constexpr std::size_t kMaxPackBytes = 8u * 1024u * 1024u;
    inline constexpr std::size_t kMaxPackThemes = 100u;
    inline constexpr int kMaxJsonDepth = 12;
    inline constexpr std::size_t kMaxNameCodePoints = 80u;
    inline constexpr std::size_t kMaxDescriptionCodePoints = 500u;
    inline constexpr std::size_t kMaxCreatorCodePoints = 80u;
    inline constexpr std::size_t kMaxTagsCount = 20u;
    inline constexpr std::size_t kMaxTagCodePoints = 40u;
    inline constexpr double kMaxRadius = 24.0;
    inline constexpr std::size_t kTokenCount = 39u;

    /** All 39 canonical colour token names in exact contract order. */
    [[nodiscard]] const std::array<const char*, kTokenCount>& canonicalTokenNames() noexcept;

    /** The 14 reserved factory Look IDs. */
    [[nodiscard]] const std::array<const char*, 14>& reservedFactoryIds() noexcept;
    [[nodiscard]] bool isReservedFactoryId (std::string_view id) noexcept;
    [[nodiscard]] bool isUserThemeId (std::string_view id) noexcept;
    [[nodiscard]] bool isValidThemeId (std::string_view id) noexcept;
    /** True when `pathText` contains path traversal, drive/root prefixes, or control characters. */
    [[nodiscard]] bool isDangerousPath (std::string_view pathText) noexcept;

    /** Generates a fresh lowercase `user.<uuid-v4>` ID. */
    [[nodiscard]] std::string generateUserThemeId();
    /** Deterministic `user.<uuid>` copy ID derived from a factory Look ID for snapshot publishing. */
    [[nodiscard]] std::string deterministicFactoryCopyId (std::string_view factoryId);

    /** Strict file hex parsing: `#RRGGBB` (opaque), plus `#RRGGBBAA` when `allowAlpha` is true.
        Converts file RGBA (`#62E2C333`) into internal JUCE ARGB (`0x3362E2C3`). */
    [[nodiscard]] std::optional<palette::Argb> parseFileHex (std::string_view text, bool allowAlpha) noexcept;
    /** Formats internal ARGB to uppercase `#RRGGBB` or `#RRGGBBAA` (when `includeAlpha` is true). */
    [[nodiscard]] std::string formatFileHex (palette::Argb argb, bool includeAlpha);

    struct FieldError
    {
        std::string file;
        std::string field;
        std::string message;
    };

    struct ThemeDocument
    {
        std::string format = kThemeFormat;
        int schemaVersion = kSchemaVersion;
        std::string id;
        int revision = 1;
        std::string name;
        std::string description;
        std::string creator;
        std::vector<std::string> tags;
        bool dark = true;
        bool editorialHeadings = false;
        bool glow = false;
        double radius = 8.0;
        double radiusSmall = 5.0;
        std::map<std::string, palette::Argb> colours;
    };

    struct ThemePackDocument
    {
        std::string format = kPackFormat;
        int schemaVersion = kSchemaVersion;
        std::string name;
        std::string description;
        std::string creator;
        std::vector<ThemeDocument> themes;
    };

    struct CurrentLookSnapshot
    {
        std::string format = kSnapshotFormat;
        int schemaVersion = kSchemaVersion;
        std::int64_t generation = 1;
        ThemeDocument theme;
    };

    struct ContrastReport
    {
        std::vector<palette::Check> requiredChecks;   ///< 17 palette::checkAll pairs + 7 onContent vs chord-degree pairs
        std::vector<palette::Check> advisoryChecks;   ///< lineStrong on panel (advisory only)

        [[nodiscard]] bool passes() const noexcept;
        [[nodiscard]] int failureCount() const noexcept;
    };

    struct RepairPreview
    {
        ThemeDocument repaired;
        ContrastReport report;
        std::vector<std::string> changes;
    };

    struct ParseThemeResult
    {
        std::optional<ThemeDocument> theme;
        ContrastReport contrast;
        std::vector<FieldError> errors;
        bool unsupportedVersion = false;

        [[nodiscard]] bool ok() const noexcept { return theme.has_value() && errors.empty(); }
        [[nodiscard]] bool okWithContrast() const noexcept { return ok() && contrast.passes(); }
    };

    struct PackEntryResult
    {
        int index = 0;
        std::optional<ThemeDocument> theme;
        ContrastReport contrast;
        std::vector<FieldError> errors;
        bool duplicateId = false;

        [[nodiscard]] bool ok() const noexcept { return theme.has_value() && errors.empty() && ! duplicateId; }
        [[nodiscard]] bool okWithContrast() const noexcept { return ok() && contrast.passes(); }
    };

    struct ParsePackResult
    {
        std::optional<ThemePackDocument> pack;
        std::vector<PackEntryResult> entries;
        std::vector<FieldError> errors;
        bool unsupportedVersion = false;

        [[nodiscard]] bool ok() const noexcept { return pack.has_value() && errors.empty(); }
    };

    struct LegacyReferenceEntry
    {
        int index = 0;
        std::string originalId;
        ThemeDocument theme;
        ContrastReport contrast;
        bool matchedFactoryId = false;
        bool identicalToFactory = false;
        bool glowRestored = false;
    };

    struct ParseLegacyReferenceResult
    {
        std::vector<LegacyReferenceEntry> entries;
        std::vector<FieldError> errors;

        [[nodiscard]] bool ok() const noexcept { return ! entries.empty() && errors.empty(); }
    };

    struct ParseSnapshotResult
    {
        std::optional<CurrentLookSnapshot> snapshot;
        ContrastReport contrast;
        std::vector<FieldError> errors;
        bool unsupportedVersion = false;

        [[nodiscard]] bool ok() const noexcept { return snapshot.has_value() && errors.empty() && contrast.passes(); }
    };

    /** Runs the 17 palette::checkAll checks + 7 independent onContent on chord-degree checks + advisory outline check. */
    [[nodiscard]] ContrastReport validateContrast (const std::map<std::string, palette::Argb>& colours);

    /** Builds a repaired copy of `doc` so all 24 mandatory checks pass. Never mutates `doc`. */
    [[nodiscard]] RepairPreview buildRepairPreview (const ThemeDocument& doc);

    /** Validates structural/metadata/style/colour fields of a ThemeDocument (without modifying it). */
    [[nodiscard]] std::vector<FieldError> validateDocument (const ThemeDocument& doc, std::string_view fileName = {});

    /** Parses and validates a single `.mrtheme.json` UTF-8 payload. */
    [[nodiscard]] ParseThemeResult parseThemeJson (std::string_view utf8, std::string_view fileName = {});

    /** Parses and validates a `.mrthemes.json` pack payload (collects per-entry status even when some fail). */
    [[nodiscard]] ParsePackResult parseThemePackJson (std::string_view utf8, std::string_view fileName = {});

    /** Parses the legacy built-in Looks reference JSON (`"Mr Music Studio built-in Looks reference"`).
        `factoryLooks` is the current registered factory catalog used to restore `glow` and detect identical built-ins. */
    [[nodiscard]] ParseLegacyReferenceResult parseLegacyReferenceJson (std::string_view utf8,
                                                                       const std::vector<ThemeDocument>& factoryLooks,
                                                                       std::string_view fileName = {});

    /** Parses and validates a `current-look.json` snapshot exchange envelope. */
    [[nodiscard]] ParseSnapshotResult parseSnapshotJson (std::string_view utf8, std::string_view fileName = {});

    /** Serializes a single ThemeDocument as canonical formatted UTF-8 JSON (uppercase hex, RGBA for accentSoft). */
    [[nodiscard]] std::string serializeThemeJson (const ThemeDocument& doc);

    /** Serializes a ThemePackDocument as canonical formatted UTF-8 JSON. */
    [[nodiscard]] std::string serializeThemePackJson (const ThemePackDocument& pack);

    /** Serializes a CurrentLookSnapshot envelope as canonical formatted UTF-8 JSON. */
    [[nodiscard]] std::string serializeSnapshotJson (const CurrentLookSnapshot& snapshot);

    /** True when two themes have identical visual tokens, style flags, radii, name, description, creator and tags. */
    [[nodiscard]] bool canonicalContentEqual (const ThemeDocument& a, const ThemeDocument& b) noexcept;

    /** Deterministic 64-bit hex fingerprint over canonical visual content (ignoring JSON formatting/key order). */
    [[nodiscard]] std::string contentFingerprint (const ThemeDocument& doc);

    /** Computes a simple 64-bit hex hash of arbitrary UTF-8 bytes (for external file change/suppression tracking). */
    [[nodiscard]] std::string hashBytesHex (std::string_view bytes);
}
