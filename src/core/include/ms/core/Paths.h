#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace ms::core
{
    /** UTF-8 conversions for std::filesystem::path.

        Never use path::string() or construct a path from a narrow std::string for user
        files: on Windows both go through the ANSI code page and break non-ASCII names
        (accents, CJK, emoji). These helpers are always UTF-8 on every platform. */
    [[nodiscard]] inline std::string pathToUtf8 (const std::filesystem::path& path)
    {
        const auto u8 = path.u8string();
        return { reinterpret_cast<const char*> (u8.data()), u8.size() };
    }

    [[nodiscard]] inline std::filesystem::path pathFromUtf8 (std::string_view utf8)
    {
        return std::filesystem::path (std::u8string (reinterpret_cast<const char8_t*> (utf8.data()), utf8.size()));
    }
}
