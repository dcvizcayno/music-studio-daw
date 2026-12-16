#pragma once

#include "MvsProductInfo.h"

#include <ms/dsp/MrVocalStudio.h>

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ms::mvs
{
    inline constexpr size_t maxPresetFileBytes = 131072; // 128 KB

    struct PresetFileData
    {
        int schemaVersion = presetSchemaVersion;
        std::string id;
        std::string name;
        std::string role = "Lead Vocal";
        std::string collection = "User";
        std::string author;
        std::string description;
        std::vector<std::string> tags;
        bool favorite = false;

        std::array<float, outerParamCount> outerParams {};
        ms::dsp::mrVocalStudio::RackState rackState = ms::dsp::mrVocalStudio::defaultRackState();
        AssignableMap assignableMap {};
    };

    /** Returns true if text contains only printable ASCII + standard whitespace and no forbidden tokens/URLs/paths. */
    [[nodiscard]] bool isSafePortableString (std::string_view text) noexcept;

    /** Sanitizes a preset metadata string by stripping control chars and potential path/URL fragments. */
    [[nodiscard]] std::string sanitizePortableMetadata (std::string_view text, size_t maxLen = 256);

    /** Encodes a portable .mvpreset JSON document (schemaVersion=1).
        Never includes device routing, personal file paths, raw audio, temporary monitor modes, or secrets. */
    [[nodiscard]] std::string encodePresetJson (const PresetFileData& preset);

    /** Strictly validates and decodes a .mvpreset JSON document.
        Leaves `out` untouched and returns false on malformed, oversized, non-ASCII,
        path-traversal, or unknown-future-schema input. */
    bool decodePresetJson (std::string_view jsonText, PresetFileData& out, std::string* errorOut = nullptr);

    /** Atomic file write helper: writes to a temporary sibling file and renames into place. */
    bool writeFileAtomic (const std::filesystem::path& path, std::string_view content, std::string* errorOut = nullptr);

    /** Reads a text file up to maxBytes; returns false if missing, unreadable, or oversized. */
    bool readFileBounded (const std::filesystem::path& path, size_t maxBytes, std::string& out, std::string* errorOut = nullptr);

    bool savePresetFile (const std::filesystem::path& path, const PresetFileData& preset, std::string* errorOut = nullptr);
    bool loadPresetFile (const std::filesystem::path& path, PresetFileData& out, std::string* errorOut = nullptr);
}
