#include <ms/model/ThemeCodec.h>
#include <ms/model/Harmony.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <random>
#include <set>
#include <sstream>
#include <variant>

namespace ms::model::theme
{
    namespace
    {
        constexpr std::array<const char*, kTokenCount> kTokens { {
            "canvas", "panel", "raised", "control", "controlHover", "controlDown",
            "hairline", "line", "lineStrong",
            "text", "textDim", "textFaint",
            "accent", "accentSoft", "onAccent", "playhead", "record",
            "success", "warning", "danger", "mute", "solo",
            "gridBar", "gridBeat", "gridStep", "blackKeyRow", "whiteKeyRow",
            "meterLow", "meterMid", "meterHigh", "meterTrack",
            "onContent",
            "band1", "band2", "band3", "band4", "band5", "band6", "band7"
        } };

        constexpr std::array<const char*, 14> kFactoryIds { {
            "studio-night", "paper-atelier", "moss-signal", "gallery", "afterglow",
            "dusk-rose", "sea-glass", "ember", "linen", "high-contrast",
            "porcelain", "paper-atelier-soft", "gallery-soft", "linen-soft"
        } };

        // ------------------------------------------------------------------ UTF-8 helpers
        struct Utf8Info
        {
            bool valid = true;
            std::size_t codePoints = 0;
            bool hasControlChar = false;
        };

        Utf8Info inspectUtf8 (std::string_view s) noexcept
        {
            Utf8Info info;
            std::size_t i = 0;
            while (i < s.size())
            {
                const auto b0 = static_cast<unsigned char> (s[i]);
                std::uint32_t cp = 0;
                std::size_t len = 0;
                if (b0 < 0x80u)
                {
                    cp = b0;
                    len = 1;
                }
                else if ((b0 & 0xE0u) == 0xC0u)
                {
                    if (i + 1 >= s.size()) { info.valid = false; return info; }
                    const auto b1 = static_cast<unsigned char> (s[i + 1]);
                    if ((b1 & 0xC0u) != 0x80u) { info.valid = false; return info; }
                    cp = ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
                    if (cp < 0x80u) { info.valid = false; return info; } // overlong
                    len = 2;
                }
                else if ((b0 & 0xF0u) == 0xE0u)
                {
                    if (i + 2 >= s.size()) { info.valid = false; return info; }
                    const auto b1 = static_cast<unsigned char> (s[i + 1]);
                    const auto b2 = static_cast<unsigned char> (s[i + 2]);
                    if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) { info.valid = false; return info; }
                    cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
                    if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) { info.valid = false; return info; }
                    len = 3;
                }
                else if ((b0 & 0xF8u) == 0xF0u)
                {
                    if (i + 3 >= s.size()) { info.valid = false; return info; }
                    const auto b1 = static_cast<unsigned char> (s[i + 1]);
                    const auto b2 = static_cast<unsigned char> (s[i + 2]);
                    const auto b3 = static_cast<unsigned char> (s[i + 3]);
                    if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) { info.valid = false; return info; }
                    cp = ((b0 & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) | ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
                    if (cp < 0x10000u || cp > 0x10FFFFu) { info.valid = false; return info; }
                    len = 4;
                }
                else
                {
                    info.valid = false;
                    return info;
                }
                if (cp < 0x20u || cp == 0x7Fu)
                    info.hasControlChar = true;
                ++info.codePoints;
                i += len;
            }
            return info;
        }

        void appendUtf8CodePoint (std::string& out, std::uint32_t cp)
        {
            if (cp < 0x80u)
                out.push_back (static_cast<char> (cp));
            else if (cp < 0x800u)
            {
                out.push_back (static_cast<char> (0xC0u | (cp >> 6)));
                out.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
            }
            else if (cp < 0x10000u)
            {
                out.push_back (static_cast<char> (0xE0u | (cp >> 12)));
                out.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
            }
            else
            {
                out.push_back (static_cast<char> (0xF0u | (cp >> 18)));
                out.push_back (static_cast<char> (0x80u | ((cp >> 12) & 0x3Fu)));
                out.push_back (static_cast<char> (0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back (static_cast<char> (0x80u | (cp & 0x3Fu)));
            }
        }

        std::string trimAscii (std::string_view s)
        {
            while (! s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n'))
                s.remove_prefix (1);
            while (! s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
                s.remove_suffix (1);
            return std::string (s);
        }

        int hexDigit (char c) noexcept
        {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        }

        bool isLowerHex (char c) noexcept
        {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        }

        bool isUuidLower (std::string_view s) noexcept
        {
            if (s.size() != 36u)
                return false;
            for (std::size_t i = 0; i < 36u; ++i)
            {
                if (i == 8u || i == 13u || i == 18u || i == 23u)
                {
                    if (s[i] != '-') return false;
                }
                else if (! isLowerHex (s[i]))
                    return false;
            }
            return true;
        }

        std::uint64_t fnv1a64 (std::string_view bytes, std::uint64_t seed = 14695981039346656037ULL) noexcept
        {
            std::uint64_t h = seed;
            for (unsigned char c : bytes)
            {
                h ^= static_cast<std::uint64_t> (c);
                h *= 1099511628211ULL;
            }
            return h;
        }

        // ------------------------------------------------------------------ Strict JSON DOM & Parser
        struct JsonValue;
        using JsonArray = std::vector<JsonValue>;
        using JsonObject = std::vector<std::pair<std::string, JsonValue>>;

        struct JsonValue
        {
            struct Number { double value = 0.0; bool isInteger = false; std::int64_t intValue = 0; };
            std::variant<std::nullptr_t, bool, Number, std::string, JsonArray, JsonObject> data;

            bool isNull() const noexcept { return std::holds_alternative<std::nullptr_t> (data); }
            bool isBool() const noexcept { return std::holds_alternative<bool> (data); }
            bool isNumber() const noexcept { return std::holds_alternative<Number> (data); }
            bool isString() const noexcept { return std::holds_alternative<std::string> (data); }
            bool isArray() const noexcept { return std::holds_alternative<JsonArray> (data); }
            bool isObject() const noexcept { return std::holds_alternative<JsonObject> (data); }

            const JsonValue* find (std::string_view key) const noexcept
            {
                if (! isObject())
                    return nullptr;
                for (const auto& [k, v] : std::get<JsonObject> (data))
                    if (k == key)
                        return &v;
                return nullptr;
            }
        };

        class StrictJsonParser
        {
        public:
            StrictJsonParser (std::string_view input, std::string fileName, std::vector<FieldError>& errs)
                : src (input), file (std::move (fileName)), errors (errs)
            {
            }

            std::optional<JsonValue> parseRoot()
            {
                // Strip UTF-8 BOM if present? No: reject or handle? RFC 8259 forbids BOM; let's check UTF-8 first.
                const auto utf8Info = inspectUtf8 (src);
                if (! utf8Info.valid)
                {
                    addError ("$", "Invalid UTF-8 byte sequence.");
                    return std::nullopt;
                }
                skipWs();
                if (pos >= src.size())
                {
                    addError ("$", "Empty JSON document.");
                    return std::nullopt;
                }
                auto val = parseValue (1, "$");
                if (! val)
                    return std::nullopt;
                skipWs();
                if (pos != src.size())
                {
                    addError ("$", "Unexpected trailing content after root JSON value.");
                    return std::nullopt;
                }
                return val;
            }

        private:
            void addError (const std::string& field, const std::string& msg)
            {
                if (errors.size() < 64u)
                    errors.push_back ({ file, field, msg });
            }

            void skipWs() noexcept
            {
                while (pos < src.size())
                {
                    const char c = src[pos];
                    if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                        ++pos;
                    else
                        break;
                }
            }

            std::optional<JsonValue> parseValue (int depth, const std::string& path)
            {
                if (depth > kMaxJsonDepth)
                {
                    addError (path, "Maximum JSON nesting depth (" + std::to_string (kMaxJsonDepth) + ") exceeded.");
                    return std::nullopt;
                }
                skipWs();
                if (pos >= src.size())
                {
                    addError (path, "Unexpected end of JSON input.");
                    return std::nullopt;
                }
                const char c = src[pos];
                if (c == '{') return parseObject (depth, path);
                if (c == '[') return parseArray (depth, path);
                if (c == '"')
                {
                    auto s = parseString (path);
                    if (! s) return std::nullopt;
                    return JsonValue { std::move (*s) };
                }
                if (c == 't')
                {
                    if (src.substr (pos, 4) == "true") { pos += 4; return JsonValue { true }; }
                    addError (path, "Malformed boolean literal.");
                    return std::nullopt;
                }
                if (c == 'f')
                {
                    if (src.substr (pos, 5) == "false") { pos += 5; return JsonValue { false }; }
                    addError (path, "Malformed boolean literal.");
                    return std::nullopt;
                }
                if (c == 'n')
                {
                    if (src.substr (pos, 4) == "null") { pos += 4; return JsonValue { nullptr }; }
                    addError (path, "Malformed null literal.");
                    return std::nullopt;
                }
                if (c == '-' || (c >= '0' && c <= '9'))
                    return parseNumber (path);

                addError (path, "Unexpected character in JSON value.");
                return std::nullopt;
            }

            std::optional<std::string> parseString (const std::string& path)
            {
                if (pos >= src.size() || src[pos] != '"')
                {
                    addError (path, "Expected opening quote for string.");
                    return std::nullopt;
                }
                ++pos;
                std::string out;
                while (pos < src.size())
                {
                    const unsigned char c = static_cast<unsigned char> (src[pos++]);
                    if (c == '"')
                        return out;
                    if (c < 0x20u)
                    {
                        addError (path, "Unescaped control character in JSON string.");
                        return std::nullopt;
                    }
                    if (c != '\\')
                    {
                        out.push_back (static_cast<char> (c));
                        continue;
                    }
                    if (pos >= src.size())
                    {
                        addError (path, "Unterminated escape sequence in JSON string.");
                        return std::nullopt;
                    }
                    const char esc = src[pos++];
                    switch (esc)
                    {
                        case '"': out.push_back ('"'); break;
                        case '\\': out.push_back ('\\'); break;
                        case '/': out.push_back ('/'); break;
                        case 'b': out.push_back ('\b'); break;
                        case 'f': out.push_back ('\f'); break;
                        case 'n': out.push_back ('\n'); break;
                        case 'r': out.push_back ('\r'); break;
                        case 't': out.push_back ('\t'); break;
                        case 'u':
                        {
                            auto readHex4 = [&]() -> std::optional<std::uint32_t> {
                                if (pos + 4 > src.size()) return std::nullopt;
                                std::uint32_t v = 0;
                                for (int k = 0; k < 4; ++k)
                                {
                                    const int d = hexDigit (src[pos++]);
                                    if (d < 0) return std::nullopt;
                                    v = (v << 4) | static_cast<std::uint32_t> (d);
                                }
                                return v;
                            };
                            const auto u1 = readHex4();
                            if (! u1)
                            {
                                addError (path, "Invalid \\uXXXX escape sequence.");
                                return std::nullopt;
                            }
                            std::uint32_t cp = *u1;
                            if (cp >= 0xD800u && cp <= 0xDBFFu)
                            {
                                if (pos + 2 > src.size() || src[pos] != '\\' || src[pos + 1] != 'u')
                                {
                                    addError (path, "Unpaired high UTF-16 surrogate in JSON string.");
                                    return std::nullopt;
                                }
                                pos += 2;
                                const auto u2 = readHex4();
                                if (! u2 || *u2 < 0xDC00u || *u2 > 0xDFFFu)
                                {
                                    addError (path, "Invalid low UTF-16 surrogate in JSON string.");
                                    return std::nullopt;
                                }
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (*u2 - 0xDC00u));
                            }
                            else if (cp >= 0xDC00u && cp <= 0xDFFFu)
                            {
                                addError (path, "Unpaired low UTF-16 surrogate in JSON string.");
                                return std::nullopt;
                            }
                            appendUtf8CodePoint (out, cp);
                            break;
                        }
                        default:
                            addError (path, "Invalid escape character in JSON string.");
                            return std::nullopt;
                    }
                }
                addError (path, "Unterminated JSON string.");
                return std::nullopt;
            }

            std::optional<JsonValue> parseNumber (const std::string& path)
            {
                const std::size_t start = pos;
                bool negative = false;
                if (src[pos] == '-')
                {
                    negative = true;
                    ++pos;
                }
                if (pos >= src.size())
                {
                    addError (path, "Incomplete number literal.");
                    return std::nullopt;
                }
                if (src[pos] == '0')
                {
                    ++pos;
                    if (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                    {
                        addError (path, "Leading zero not allowed in JSON number.");
                        return std::nullopt;
                    }
                }
                else if (src[pos] >= '1' && src[pos] <= '9')
                {
                    while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                        ++pos;
                }
                else
                {
                    addError (path, "Malformed JSON number.");
                    return std::nullopt;
                }
                bool hasFracOrExp = false;
                if (pos < src.size() && src[pos] == '.')
                {
                    hasFracOrExp = true;
                    ++pos;
                    if (pos >= src.size() || src[pos] < '0' || src[pos] > '9')
                    {
                        addError (path, "Expected digit after decimal point in JSON number.");
                        return std::nullopt;
                    }
                    while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                        ++pos;
                }
                if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E'))
                {
                    hasFracOrExp = true;
                    ++pos;
                    if (pos < src.size() && (src[pos] == '+' || src[pos] == '-'))
                        ++pos;
                    if (pos >= src.size() || src[pos] < '0' || src[pos] > '9')
                    {
                        addError (path, "Expected exponent digits in JSON number.");
                        return std::nullopt;
                    }
                    while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9')
                        ++pos;
                }

                const std::string numText (src.substr (start, pos - start));
                char* endPtr = nullptr;
                const double dv = std::strtod (numText.c_str(), &endPtr);
                if (endPtr != numText.c_str() + numText.size() || ! std::isfinite (dv))
                {
                    addError (path, "Non-finite or out-of-range JSON number.");
                    return std::nullopt;
                }

                JsonValue::Number num;
                num.value = dv;
                if (! hasFracOrExp)
                {
                    char* intEnd = nullptr;
                    errno = 0;
                    const long long iv = std::strtoll (numText.c_str(), &intEnd, 10);
                    if (errno == 0 && intEnd == numText.c_str() + numText.size() && (! negative || iv <= 0))
                    {
                        num.isInteger = true;
                        num.intValue = static_cast<std::int64_t> (iv);
                    }
                }
                return JsonValue { num };
            }

            std::optional<JsonValue> parseArray (int depth, const std::string& path)
            {
                ++pos; // '['
                JsonArray arr;
                skipWs();
                if (pos < src.size() && src[pos] == ']')
                {
                    ++pos;
                    return JsonValue { std::move (arr) };
                }
                std::size_t idx = 0;
                while (true)
                {
                    auto elem = parseValue (depth + 1, path + "[" + std::to_string (idx) + "]");
                    if (! elem)
                        return std::nullopt;
                    arr.push_back (std::move (*elem));
                    ++idx;
                    skipWs();
                    if (pos >= src.size())
                    {
                        addError (path, "Unterminated JSON array.");
                        return std::nullopt;
                    }
                    if (src[pos] == ']')
                    {
                        ++pos;
                        return JsonValue { std::move (arr) };
                    }
                    if (src[pos] != ',')
                    {
                        addError (path, "Expected ',' or ']' in JSON array.");
                        return std::nullopt;
                    }
                    ++pos;
                }
            }

            std::optional<JsonValue> parseObject (int depth, const std::string& path)
            {
                ++pos; // '{'
                JsonObject obj;
                std::set<std::string> seenKeys;
                skipWs();
                if (pos < src.size() && src[pos] == '}')
                {
                    ++pos;
                    return JsonValue { std::move (obj) };
                }
                while (true)
                {
                    skipWs();
                    if (pos >= src.size() || src[pos] != '"')
                    {
                        addError (path, "Expected string key in JSON object.");
                        return std::nullopt;
                    }
                    auto key = parseString (path);
                    if (! key)
                        return std::nullopt;
                    const std::string childPath = path == "$" ? *key : (path + "." + *key);
                    if (! seenKeys.insert (*key).second)
                    {
                        addError (childPath, "Duplicate key '" + *key + "' in JSON object.");
                        return std::nullopt;
                    }
                    skipWs();
                    if (pos >= src.size() || src[pos] != ':')
                    {
                        addError (childPath, "Expected ':' after object key.");
                        return std::nullopt;
                    }
                    ++pos;
                    auto val = parseValue (depth + 1, childPath);
                    if (! val)
                        return std::nullopt;
                    obj.emplace_back (std::move (*key), std::move (*val));
                    skipWs();
                    if (pos >= src.size())
                    {
                        addError (path, "Unterminated JSON object.");
                        return std::nullopt;
                    }
                    if (src[pos] == '}')
                    {
                        ++pos;
                        return JsonValue { std::move (obj) };
                    }
                    if (src[pos] != ',')
                    {
                        addError (path, "Expected ',' or '}' in JSON object.");
                        return std::nullopt;
                    }
                    ++pos;
                }
            }

            std::string_view src;
            std::string file;
            std::vector<FieldError>& errors;
            std::size_t pos = 0;
        };

        // ------------------------------------------------------------------ JSON serialization helpers
        std::string jsonEscape (std::string_view s)
        {
            std::string out;
            out.reserve (s.size() + 2);
            out.push_back ('"');
            for (unsigned char c : s)
            {
                switch (c)
                {
                    case '"':  out += "\\\""; break;
                    case '\\': out += "\\\\"; break;
                    case '\b': out += "\\b"; break;
                    case '\f': out += "\\f"; break;
                    case '\n': out += "\\n"; break;
                    case '\r': out += "\\r"; break;
                    case '\t': out += "\\t"; break;
                    default:
                        if (c < 0x20u)
                        {
                            char buf[8];
                            std::snprintf (buf, sizeof (buf), "\\u%04x", static_cast<unsigned> (c));
                            out += buf;
                        }
                        else
                            out.push_back (static_cast<char> (c));
                        break;
                }
            }
            out.push_back ('"');
            return out;
        }

        std::string formatNumber (double v)
        {
            if (! std::isfinite (v))
                return "0";
            const double rounded = std::round (v);
            if (std::abs (v - rounded) < 1e-6)
                return std::to_string (static_cast<long long> (rounded));
            std::ostringstream oss;
            oss << std::fixed << std::setprecision (2) << v;
            auto s = oss.str();
            while (! s.empty() && s.back() == '0') s.pop_back();
            if (! s.empty() && s.back() == '.') s.pop_back();
            return s;
        }

        void appendThemeJson (std::string& out, const ThemeDocument& doc, int indentSpaces)
        {
            const std::string ind (static_cast<std::size_t> (indentSpaces), ' ');
            const std::string ind2 (static_cast<std::size_t> (indentSpaces + 2), ' ');
            const std::string ind4 (static_cast<std::size_t> (indentSpaces + 4), ' ');

            out += "{\n";
            out += ind2 + "\"format\": " + jsonEscape (kThemeFormat) + ",\n";
            out += ind2 + "\"schemaVersion\": " + std::to_string (kSchemaVersion) + ",\n";
            out += ind2 + "\"id\": " + jsonEscape (doc.id) + ",\n";
            out += ind2 + "\"revision\": " + std::to_string (std::max (1, doc.revision)) + ",\n";
            out += ind2 + "\"name\": " + jsonEscape (doc.name) + ",\n";
            if (! doc.description.empty())
                out += ind2 + "\"description\": " + jsonEscape (doc.description) + ",\n";
            if (! doc.creator.empty())
                out += ind2 + "\"creator\": " + jsonEscape (doc.creator) + ",\n";
            if (! doc.tags.empty())
            {
                out += ind2 + "\"tags\": [";
                for (std::size_t i = 0; i < doc.tags.size(); ++i)
                {
                    if (i > 0) out += ", ";
                    out += jsonEscape (doc.tags[i]);
                }
                out += "],\n";
            }
            out += ind2 + "\"dark\": " + std::string (doc.dark ? "true" : "false") + ",\n";
            out += ind2 + "\"editorialHeadings\": " + std::string (doc.editorialHeadings ? "true" : "false") + ",\n";
            out += ind2 + "\"glow\": " + std::string (doc.glow ? "true" : "false") + ",\n";
            out += ind2 + "\"radius\": " + formatNumber (doc.radius) + ",\n";
            out += ind2 + "\"radiusSmall\": " + formatNumber (doc.radiusSmall) + ",\n";
            out += ind2 + "\"colours\": {\n";
            for (std::size_t i = 0; i < kTokens.size(); ++i)
            {
                const std::string key = kTokens[i];
                const auto it = doc.colours.find (key);
                const palette::Argb argb = it != doc.colours.end() ? it->second : 0xFF000000u;
                const bool isAccentSoft = (key == "accentSoft");
                const bool includeAlpha = isAccentSoft && (((argb >> 24) & 0xFFu) != 0xFFu);
                out += ind4 + jsonEscape (key) + ": " + jsonEscape (formatFileHex (argb, includeAlpha));
                if (i + 1 < kTokens.size())
                    out += ",";
                out += "\n";
            }
            out += ind2 + "}\n";
            out += ind + "}";
        }

        // ------------------------------------------------------------------ Theme object decoder
        std::string joinField (const std::string& prefix, std::string_view field)
        {
            if (prefix.empty()) return std::string (field);
            return prefix + "." + std::string (field);
        }

        bool isAllowedThemeKey (std::string_view k) noexcept
        {
            static constexpr std::array<const char*, 14> allowed { {
                "format", "schemaVersion", "id", "revision", "name",
                "description", "creator", "tags",
                "dark", "editorialHeadings", "glow", "radius", "radiusSmall", "colours"
            } };
            for (const char* a : allowed)
                if (k == a) return true;
            return false;
        }

        std::optional<ThemeDocument> decodeThemeObject (const JsonValue& root,
                                                        std::string_view fileName,
                                                        const std::string& fieldPrefix,
                                                        std::vector<FieldError>& errors,
                                                        bool& unsupportedVersion)
        {
            const std::string file (fileName);
            auto err = [&] (std::string_view field, const std::string& msg) {
                errors.push_back ({ file, joinField (fieldPrefix, field), msg });
            };

            if (! root.isObject())
            {
                errors.push_back ({ file, fieldPrefix.empty() ? "$" : fieldPrefix, "Expected JSON object for theme." });
                return std::nullopt;
            }

            // Reject unknown keys
            for (const auto& [k, _] : std::get<JsonObject> (root.data))
                if (! isAllowedThemeKey (k))
                    err (k, "Unknown field '" + k + "' is not allowed in v1 theme format.");

            ThemeDocument doc;

            // format
            if (const auto* f = root.find ("format"))
            {
                if (! f->isString() || std::get<std::string> (f->data) != kThemeFormat)
                    err ("format", std::string ("Expected format '") + kThemeFormat + "'.");
            }
            else
                err ("format", "Missing required field 'format'.");

            // schemaVersion
            if (const auto* sv = root.find ("schemaVersion"))
            {
                if (! sv->isNumber() || ! std::get<JsonValue::Number> (sv->data).isInteger)
                    err ("schemaVersion", "schemaVersion must be an integer.");
                else
                {
                    const auto v = std::get<JsonValue::Number> (sv->data).intValue;
                    if (v != kSchemaVersion)
                    {
                        unsupportedVersion = true;
                        err ("schemaVersion", "Unsupported schemaVersion " + std::to_string (v) + " (expected 1).");
                    }
                    else
                        doc.schemaVersion = static_cast<int> (v);
                }
            }
            else
                err ("schemaVersion", "Missing required field 'schemaVersion'.");

            // id
            if (const auto* idVal = root.find ("id"))
            {
                if (! idVal->isString())
                    err ("id", "Theme id must be a string.");
                else
                {
                    doc.id = std::get<std::string> (idVal->data);
                    if (isDangerousPath (doc.id) || ! isValidThemeId (doc.id))
                        err ("id", "Invalid theme id '" + doc.id + "'. Expected 'user.<lowercase-uuid>' or a valid factory ID.");
                }
            }
            else
                err ("id", "Missing required field 'id'.");

            // revision
            if (const auto* rev = root.find ("revision"))
            {
                if (! rev->isNumber() || ! std::get<JsonValue::Number> (rev->data).isInteger)
                    err ("revision", "revision must be an integer >= 1.");
                else
                {
                    const auto rv = std::get<JsonValue::Number> (rev->data).intValue;
                    if (rv < 1 || rv > std::numeric_limits<int>::max())
                        err ("revision", "revision must be >= 1.");
                    else
                        doc.revision = static_cast<int> (rv);
                }
            }
            else
                err ("revision", "Missing required field 'revision'.");

            // name
            if (const auto* nm = root.find ("name"))
            {
                if (! nm->isString())
                    err ("name", "name must be a string.");
                else
                {
                    const auto& raw = std::get<std::string> (nm->data);
                    const auto info = inspectUtf8 (raw);
                    const auto trimmed = trimAscii (raw);
                    const auto tInfo = inspectUtf8 (trimmed);
                    if (! info.valid || info.hasControlChar)
                        err ("name", "name contains invalid UTF-8 or control characters.");
                    else if (trimmed.empty() || tInfo.codePoints > kMaxNameCodePoints)
                        err ("name", "name must be 1 to 80 Unicode characters after trimming.");
                    else
                        doc.name = trimmed;
                }
            }
            else
                err ("name", "Missing required field 'name'.");

            // optional description
            if (const auto* d = root.find ("description"))
            {
                if (! d->isString())
                    err ("description", "description must be a string.");
                else
                {
                    const auto& raw = std::get<std::string> (d->data);
                    const auto info = inspectUtf8 (raw);
                    if (! info.valid || info.hasControlChar)
                        err ("description", "description contains invalid UTF-8 or control characters.");
                    else if (info.codePoints > kMaxDescriptionCodePoints)
                        err ("description", "description must be at most 500 Unicode characters.");
                    else
                        doc.description = trimAscii (raw);
                }
            }

            // optional creator
            if (const auto* cr = root.find ("creator"))
            {
                if (! cr->isString())
                    err ("creator", "creator must be a string.");
                else
                {
                    const auto& raw = std::get<std::string> (cr->data);
                    const auto info = inspectUtf8 (raw);
                    if (! info.valid || info.hasControlChar)
                        err ("creator", "creator contains invalid UTF-8 or control characters.");
                    else if (info.codePoints > kMaxCreatorCodePoints)
                        err ("creator", "creator must be at most 80 Unicode characters.");
                    else
                        doc.creator = trimAscii (raw);
                }
            }

            // optional tags
            if (const auto* tg = root.find ("tags"))
            {
                if (! tg->isArray())
                    err ("tags", "tags must be an array of strings.");
                else
                {
                    const auto& arr = std::get<JsonArray> (tg->data);
                    if (arr.size() > kMaxTagsCount)
                        err ("tags", "tags must contain at most 20 items.");
                    for (std::size_t i = 0; i < arr.size() && i < kMaxTagsCount; ++i)
                    {
                        const std::string tagField = "tags[" + std::to_string (i) + "]";
                        if (! arr[i].isString())
                            err (tagField, "Each tag must be a string.");
                        else
                        {
                            const auto& raw = std::get<std::string> (arr[i].data);
                            const auto info = inspectUtf8 (raw);
                            const auto trimmed = trimAscii (raw);
                            const auto tInfo = inspectUtf8 (trimmed);
                            if (! info.valid || info.hasControlChar)
                                err (tagField, "Tag contains invalid UTF-8 or control characters.");
                            else if (trimmed.empty() || tInfo.codePoints > kMaxTagCodePoints)
                                err (tagField, "Tag must be 1 to 40 Unicode characters.");
                            else
                                doc.tags.push_back (trimmed);
                        }
                    }
                }
            }

            // style booleans
            auto readBool = [&] (const char* name, bool& dest) {
                if (const auto* v = root.find (name))
                {
                    if (! v->isBool())
                        err (name, std::string (name) + " must be a boolean.");
                    else
                        dest = std::get<bool> (v->data);
                }
                else
                    err (name, std::string ("Missing required boolean field '") + name + "'.");
            };
            readBool ("dark", doc.dark);
            readBool ("editorialHeadings", doc.editorialHeadings);
            readBool ("glow", doc.glow);

            // radius & radiusSmall
            bool hasRadius = false;
            if (const auto* r = root.find ("radius"))
            {
                if (! r->isNumber())
                    err ("radius", "radius must be a finite number in [0, 24].");
                else
                {
                    const double v = std::get<JsonValue::Number> (r->data).value;
                    if (! std::isfinite (v) || v < 0.0 || v > kMaxRadius)
                        err ("radius", "radius must be between 0 and 24.");
                    else
                    {
                        doc.radius = v;
                        hasRadius = true;
                    }
                }
            }
            else
                err ("radius", "Missing required field 'radius'.");

            if (const auto* rs = root.find ("radiusSmall"))
            {
                if (! rs->isNumber())
                    err ("radiusSmall", "radiusSmall must be a finite number in [0, radius].");
                else
                {
                    const double v = std::get<JsonValue::Number> (rs->data).value;
                    if (! std::isfinite (v) || v < 0.0 || (hasRadius && v > doc.radius + 1e-9) || v > kMaxRadius)
                        err ("radiusSmall", "radiusSmall must be between 0 and radius.");
                    else
                        doc.radiusSmall = v;
                }
            }
            else
                err ("radiusSmall", "Missing required field 'radiusSmall'.");

            // colours
            if (const auto* cols = root.find ("colours"))
            {
                if (! cols->isObject())
                    err ("colours", "colours must be an object with all 39 colour tokens.");
                else
                {
                    const std::set<std::string> known (kTokens.begin(), kTokens.end());
                    for (const auto& [k, v] : std::get<JsonObject> (cols->data))
                    {
                        const std::string cField = "colours." + k;
                        if (known.count (k) == 0)
                        {
                            err (cField, "Unknown colour token '" + k + "'.");
                            continue;
                        }
                        if (! v.isString())
                        {
                            err (cField, "Colour token '" + k + "' must be a hex string.");
                            continue;
                        }
                        const bool allowAlpha = (k == "accentSoft");
                        const auto parsed = parseFileHex (std::get<std::string> (v.data), allowAlpha);
                        if (! parsed)
                        {
                            err (cField, allowAlpha
                                 ? "Invalid hex colour for accentSoft (expected #RRGGBB or #RRGGBBAA)."
                                 : "Invalid opaque hex colour for '" + k + "' (expected 6-digit #RRGGBB).");
                            continue;
                        }
                        doc.colours[k] = *parsed;
                    }
                    for (const char* req : kTokens)
                    {
                        if (doc.colours.count (req) == 0)
                            err (std::string ("colours.") + req, std::string ("Missing required colour token '") + req + "'.");
                    }
                }
            }
            else
                err ("colours", "Missing required object 'colours'.");

            if (! errors.empty())
                return std::nullopt;
            return doc;
        }

        palette::Argb pushColorToward (palette::Argb fg, palette::Argb toward, palette::Argb bg, double minRatio) noexcept
        {
            for (int step = 0; step <= 50 && palette::contrast (fg, bg) + 1e-9 < minRatio; ++step)
                fg = palette::mix (fg, toward, 0.06);
            return palette::contrast (fg, bg) + 1e-9 >= minRatio ? fg : toward;
        }
    }

    // ---------------------------------------------------------------------- public helpers
    const std::array<const char*, kTokenCount>& canonicalTokenNames() noexcept
    {
        return kTokens;
    }

    const std::array<const char*, 14>& reservedFactoryIds() noexcept
    {
        return kFactoryIds;
    }

    bool isReservedFactoryId (std::string_view id) noexcept
    {
        for (const char* f : kFactoryIds)
            if (id == f) return true;
        return false;
    }

    bool isUserThemeId (std::string_view id) noexcept
    {
        if (id.size() != 41u || id.substr (0, 5) != "user.")
            return false;
        return isUuidLower (id.substr (5));
    }

    bool isValidThemeId (std::string_view id) noexcept
    {
        return isReservedFactoryId (id) || isUserThemeId (id);
    }

    bool isDangerousPath (std::string_view pathText) noexcept
    {
        if (pathText.empty())
            return true;
        if (pathText.find ("..") != std::string_view::npos)
            return true;
        for (unsigned char c : pathText)
        {
            if (c < 0x20u || c == 0x7Fu || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
                return true;
        }
        return false;
    }

    std::string generateUserThemeId()
    {
        std::random_device rd;
        std::mt19937_64 gen ((static_cast<std::uint64_t> (rd()) << 32) ^ static_cast<std::uint64_t> (rd()));
        std::uint64_t hi = gen();
        std::uint64_t lo = gen();
        // RFC 4122 UUID v4 bits
        hi = (hi & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
        lo = (lo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
        char buf[48];
        std::snprintf (buf, sizeof (buf),
                       "user.%08x-%04x-%04x-%04x-%012llx",
                       static_cast<unsigned> ((hi >> 32) & 0xFFFFFFFFu),
                       static_cast<unsigned> ((hi >> 16) & 0xFFFFu),
                       static_cast<unsigned> (hi & 0xFFFFu),
                       static_cast<unsigned> ((lo >> 48) & 0xFFFFu),
                       static_cast<unsigned long long> (lo & 0x0000FFFFFFFFFFFFULL));
        return buf;
    }

    std::string deterministicFactoryCopyId (std::string_view factoryId)
    {
        const std::uint64_t h1 = fnv1a64 (factoryId, 14695981039346656037ULL);
        const std::uint64_t h2 = fnv1a64 (factoryId, 0x9E3779B97F4A7C15ULL);
        const std::uint64_t hi = (h1 & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000005000ULL;
        const std::uint64_t lo = (h2 & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
        char buf[48];
        std::snprintf (buf, sizeof (buf),
                       "user.%08x-%04x-%04x-%04x-%012llx",
                       static_cast<unsigned> ((hi >> 32) & 0xFFFFFFFFu),
                       static_cast<unsigned> ((hi >> 16) & 0xFFFFu),
                       static_cast<unsigned> (hi & 0xFFFFu),
                       static_cast<unsigned> ((lo >> 48) & 0xFFFFu),
                       static_cast<unsigned long long> (lo & 0x0000FFFFFFFFFFFFULL));
        return buf;
    }

    std::optional<palette::Argb> parseFileHex (std::string_view text, bool allowAlpha) noexcept
    {
        if (text.empty() || text.front() != '#')
            return std::nullopt;
        text.remove_prefix (1);
        if (text.size() != 6u && ! (allowAlpha && text.size() == 8u))
            return std::nullopt;

        auto byteAt = [&] (std::size_t idx) noexcept -> int {
            const int hi = hexDigit (text[idx]);
            const int lo = hexDigit (text[idx + 1]);
            return (hi < 0 || lo < 0) ? -1 : ((hi << 4) | lo);
        };
        const int r = byteAt (0);
        const int g = byteAt (2);
        const int b = byteAt (4);
        if (r < 0 || g < 0 || b < 0)
            return std::nullopt;
        int a = 0xFF;
        if (text.size() == 8u)
        {
            a = byteAt (6);
            if (a < 0)
                return std::nullopt;
        }
        return (static_cast<palette::Argb> (a) << 24)
             | (static_cast<palette::Argb> (r) << 16)
             | (static_cast<palette::Argb> (g) << 8)
             | static_cast<palette::Argb> (b);
    }

    std::string formatFileHex (palette::Argb argb, bool includeAlpha)
    {
        const unsigned a = (argb >> 24) & 0xFFu;
        const unsigned r = (argb >> 16) & 0xFFu;
        const unsigned g = (argb >> 8) & 0xFFu;
        const unsigned b = argb & 0xFFu;
        char buf[12];
        if (includeAlpha)
            std::snprintf (buf, sizeof (buf), "#%02X%02X%02X%02X", r, g, b, a);
        else
            std::snprintf (buf, sizeof (buf), "#%02X%02X%02X", r, g, b);
        return buf;
    }

    // ---------------------------------------------------------------------- contrast & repair
    bool ContrastReport::passes() const noexcept
    {
        return std::all_of (requiredChecks.begin(), requiredChecks.end(),
                            [] (const palette::Check& c) { return c.passes(); });
    }

    int ContrastReport::failureCount() const noexcept
    {
        int n = 0;
        for (const auto& c : requiredChecks)
            if (! c.passes()) ++n;
        return n;
    }

    ContrastReport validateContrast (const std::map<std::string, palette::Argb>& colours)
    {
        ContrastReport rep;
        rep.requiredChecks = palette::checkAll (colours);

        static constexpr std::array<const char*, 7> degreeNames { {
            "degreeI", "degreeii", "degreeiii", "degreeIV", "degreeV", "degreevi", "degreevii"
        } };
        const auto onContentIt = colours.find ("onContent");
        for (int d = 0; d < 7; ++d)
        {
            palette::Check chk { "onContent", degreeNames[static_cast<std::size_t> (d)], 0.0, 4.5 };
            if (onContentIt != colours.end())
                chk.ratio = palette::contrast (onContentIt->second, harmony::degreeColour (d));
            rep.requiredChecks.push_back (std::move (chk));
        }

        // Advisory outline check (distinct from mandatory failures).
        palette::Check adv { "lineStrong", "panel", 0.0, 1.5 };
        const auto ls = colours.find ("lineStrong");
        const auto pn = colours.find ("panel");
        if (ls != colours.end() && pn != colours.end())
            adv.ratio = palette::contrast (ls->second, pn->second);
        rep.advisoryChecks.push_back (std::move (adv));

        return rep;
    }

    RepairPreview buildRepairPreview (const ThemeDocument& doc)
    {
        RepairPreview out;
        out.repaired = doc;
        auto& c = out.repaired.colours;

        // Fill any missing tokens from a safe dark/light baseline first.
        if (c.count ("canvas") == 0) c["canvas"] = doc.dark ? 0xFF0C0E12u : 0xFFF1ECE3u;
        if (c.count ("accent") == 0) c["accent"] = doc.dark ? 0xFF8B7CFFu : 0xFFC4471Fu;
        if (c.size() < kTokenCount)
        {
            palette::Input in;
            in.canvas = c["canvas"];
            in.accent = c["accent"];
            if (c.count ("panel")) in.panel = c["panel"];
            if (c.count ("control")) in.control = c["control"];
            if (c.count ("text")) in.text = c["text"];
            const auto derived = palette::derive (in);
            for (const char* tok : kTokens)
            {
                if (c.count (tok) == 0)
                {
                    c[tok] = derived.colours.at (tok);
                    out.changes.push_back (std::string ("Added missing token ") + tok + " (" + formatFileHex (c[tok], std::string_view (tok) == "accentSoft") + ").");
                }
            }
        }

        const palette::Argb white = 0xFFFFFFFFu, black = 0xFF000000u;
        const palette::Argb panel = c["panel"];
        const palette::Argb textTarget = palette::contrast (white, panel) >= palette::contrast (black, panel) ? white : black;
        const palette::Argb surfaceTarget = (textTarget == white) ? black : white;

        // 0. Ensure surfaces behind `text` can actually achieve 4.5:1 against textTarget
        // (handles mixed-polarity themes where e.g. canvas is dark while panel is light).
        for (const char* bg : { "panel", "canvas", "control", "controlHover", "controlDown" })
        {
            const palette::Argb orig = c[bg];
            if (palette::contrast (textTarget, orig) + 1e-9 < 4.5)
            {
                palette::Argb fixed = orig;
                for (int step = 0; step <= 50 && palette::contrast (textTarget, fixed) + 1e-9 < 4.5; ++step)
                {
                    const auto next = palette::mix (fixed, surfaceTarget, 0.08);
                    if (next == fixed)
                        break;
                    fixed = next;
                }
                if (palette::contrast (textTarget, fixed) + 1e-9 < 4.5)
                    fixed = surfaceTarget;
                if (fixed != orig)
                {
                    c[bg] = fixed;
                    out.changes.push_back (std::string ("Adjusted ") + bg + " from " + formatFileHex (orig, false) + " to " + formatFileHex (fixed, false) + ".");
                }
            }
        }
        const palette::Argb repairedPanel = c["panel"];

        // 1. text on canvas/panel/control/controlHover/controlDown >= 4.5
        {
            const palette::Argb orig = c["text"];
            palette::Argb t = orig;
            auto worstText = [&] (palette::Argb candidate) {
                double w = 99.0;
                for (const char* bg : { "canvas", "panel", "control", "controlHover", "controlDown" })
                    w = std::min (w, palette::contrast (candidate, c[bg]));
                return w;
            };
            for (int step = 0; step <= 50 && worstText (t) + 1e-9 < 4.5; ++step)
            {
                const auto next = palette::mix (t, textTarget, 0.08);
                if (next == t)
                    break;
                t = next;
            }
            if (worstText (t) + 1e-9 < 4.5)
                t = textTarget;
            if (t != orig)
            {
                c["text"] = t;
                out.changes.push_back ("Adjusted text from " + formatFileHex (orig, false) + " to " + formatFileHex (t, false) + ".");
            }
        }

        // 2. textDim on panel & control >= 4.5
        {
            const palette::Argb orig = c["textDim"];
            palette::Argb td = orig;
            for (int step = 0; step <= 50 && std::min (palette::contrast (td, c["panel"]), palette::contrast (td, c["control"])) + 1e-9 < 4.5; ++step)
            {
                const auto next = palette::mix (td, c["text"], 0.08);
                if (next == td)
                    break;
                td = next;
            }
            if (std::min (palette::contrast (td, c["panel"]), palette::contrast (td, c["control"])) + 1e-9 < 4.5)
                td = c["text"];
            if (td != orig)
            {
                c["textDim"] = td;
                out.changes.push_back ("Adjusted textDim from " + formatFileHex (orig, false) + " to " + formatFileHex (td, false) + ".");
            }
        }

        // 3. textFaint on panel >= 3.0
        {
            const palette::Argb orig = c["textFaint"];
            const palette::Argb tf = pushColorToward (orig, c["text"], repairedPanel, 3.0);
            if (tf != orig)
            {
                c["textFaint"] = tf;
                out.changes.push_back ("Adjusted textFaint from " + formatFileHex (orig, false) + " to " + formatFileHex (tf, false) + ".");
            }
        }

        // 4. accent on panel >= 3.0 and onAccent on accent >= 4.5
        {
            const palette::Argb origAcc = c["accent"];
            const palette::Argb origOn = c["onAccent"];
            palette::Argb acc = pushColorToward (origAcc, textTarget, repairedPanel, 3.0);
            palette::Argb onAcc = origOn;
            if (palette::contrast (onAcc, acc) + 1e-9 < 4.5)
                onAcc = palette::textOn (acc, black, white);
            for (int step = 0; step <= 40 && palette::contrast (onAcc, acc) + 1e-9 < 4.5; ++step)
            {
                const auto next = palette::mix (acc, onAcc == white ? black : white, 0.06);
                if (next == acc)
                    break;
                acc = next;
                onAcc = palette::textOn (acc, black, white);
            }
            if (acc != origAcc)
            {
                c["accent"] = acc;
                out.changes.push_back ("Adjusted accent from " + formatFileHex (origAcc, false) + " to " + formatFileHex (acc, false) + ".");
            }
            if (onAcc != origOn)
            {
                c["onAccent"] = onAcc;
                out.changes.push_back ("Adjusted onAccent from " + formatFileHex (origOn, false) + " to " + formatFileHex (onAcc, false) + ".");
            }
        }

        // 5. band1..7 on panel >= 3.0
        for (int b = 1; b <= 7; ++b)
        {
            const std::string key = "band" + std::to_string (b);
            const palette::Argb orig = c[key];
            const palette::Argb fixed = pushColorToward (orig, textTarget, repairedPanel, 3.0);
            if (fixed != orig)
            {
                c[key] = fixed;
                out.changes.push_back ("Adjusted " + key + " from " + formatFileHex (orig, false) + " to " + formatFileHex (fixed, false) + ".");
            }
        }

        // 6. onContent on all 7 chord-degree colours >= 4.5
        {
            const palette::Argb orig = c["onContent"];
            auto worstDeg = [] (palette::Argb fg) {
                double w = 99.0;
                for (int d = 0; d < 7; ++d)
                    w = std::min (w, palette::contrast (fg, harmony::degreeColour (d)));
                return w;
            };
            if (worstDeg (orig) + 1e-9 < 4.5)
            {
                const palette::Argb fixed = worstDeg (0xFF101216u) >= 4.5 ? 0xFF101216u : black;
                c["onContent"] = fixed;
                out.changes.push_back ("Adjusted onContent from " + formatFileHex (orig, false) + " to " + formatFileHex (fixed, false) + ".");
            }
        }

        out.report = validateContrast (c);
        return out;
    }

    // ---------------------------------------------------------------------- document validation
    std::vector<FieldError> validateDocument (const ThemeDocument& doc, std::string_view fileName)
    {
        std::vector<FieldError> errors;
        const std::string file (fileName);
        auto err = [&] (const std::string& field, const std::string& msg) {
            errors.push_back ({ file, field, msg });
        };

        if (doc.format != kThemeFormat)
            err ("format", std::string ("Expected format '") + kThemeFormat + "'.");
        if (doc.schemaVersion != kSchemaVersion)
            err ("schemaVersion", "Unsupported schemaVersion " + std::to_string (doc.schemaVersion) + ".");
        if (isDangerousPath (doc.id) || ! isValidThemeId (doc.id))
            err ("id", "Invalid theme id '" + doc.id + "'.");
        if (doc.revision < 1)
            err ("revision", "revision must be >= 1.");

        const auto nameInfo = inspectUtf8 (doc.name);
        const auto nameTrimmed = trimAscii (doc.name);
        if (! nameInfo.valid || nameInfo.hasControlChar || nameTrimmed.empty() || inspectUtf8 (nameTrimmed).codePoints > kMaxNameCodePoints)
            err ("name", "name must be 1..80 valid UTF-8 characters without control chars.");

        const auto descInfo = inspectUtf8 (doc.description);
        if (! descInfo.valid || descInfo.hasControlChar || descInfo.codePoints > kMaxDescriptionCodePoints)
            err ("description", "description must be <= 500 valid UTF-8 characters without control chars.");

        const auto crInfo = inspectUtf8 (doc.creator);
        if (! crInfo.valid || crInfo.hasControlChar || crInfo.codePoints > kMaxCreatorCodePoints)
            err ("creator", "creator must be <= 80 valid UTF-8 characters without control chars.");

        if (doc.tags.size() > kMaxTagsCount)
            err ("tags", "At most 20 tags allowed.");
        for (std::size_t i = 0; i < doc.tags.size(); ++i)
        {
            const auto ti = inspectUtf8 (doc.tags[i]);
            if (! ti.valid || ti.hasControlChar || trimAscii (doc.tags[i]).empty() || ti.codePoints > kMaxTagCodePoints)
                err ("tags[" + std::to_string (i) + "]", "Tag must be 1..40 valid UTF-8 characters without control chars.");
        }

        if (! std::isfinite (doc.radius) || doc.radius < 0.0 || doc.radius > kMaxRadius)
            err ("radius", "radius must be finite in [0, 24].");
        if (! std::isfinite (doc.radiusSmall) || doc.radiusSmall < 0.0 || doc.radiusSmall > doc.radius + 1e-9 || doc.radiusSmall > kMaxRadius)
            err ("radiusSmall", "radiusSmall must be finite in [0, radius].");

        const std::set<std::string> known (kTokens.begin(), kTokens.end());
        for (const auto& [k, v] : doc.colours)
        {
            if (known.count (k) == 0)
                err ("colours." + k, "Unknown colour token '" + k + "'.");
            else if (k != "accentSoft" && (((v >> 24) & 0xFFu) != 0xFFu))
                err ("colours." + k, "Token '" + k + "' must be opaque in v1.");
        }
        for (const char* req : kTokens)
            if (doc.colours.count (req) == 0)
                err (std::string ("colours.") + req, std::string ("Missing required colour token '") + req + "'.");

        return errors;
    }

    // ---------------------------------------------------------------------- parsers
    ParseThemeResult parseThemeJson (std::string_view utf8, std::string_view fileName)
    {
        ParseThemeResult res;
        if (utf8.size() > kMaxLookBytes)
        {
            res.errors.push_back ({ std::string (fileName), "$",
                                    "Theme file exceeds the 128 KiB safety limit (" + std::to_string (utf8.size()) + " bytes)." });
            return res;
        }
        StrictJsonParser parser (utf8, std::string (fileName), res.errors);
        const auto root = parser.parseRoot();
        if (! root || ! res.errors.empty())
            return res;

        auto doc = decodeThemeObject (*root, fileName, {}, res.errors, res.unsupportedVersion);
        if (doc)
        {
            res.contrast = validateContrast (doc->colours);
            res.theme = std::move (*doc);
        }
        return res;
    }

    ParsePackResult parseThemePackJson (std::string_view utf8, std::string_view fileName)
    {
        ParsePackResult res;
        const std::string file (fileName);
        if (utf8.size() > kMaxPackBytes)
        {
            res.errors.push_back ({ file, "$",
                                    "Theme pack exceeds the 8 MiB safety limit (" + std::to_string (utf8.size()) + " bytes)." });
            return res;
        }
        StrictJsonParser parser (utf8, file, res.errors);
        const auto root = parser.parseRoot();
        if (! root || ! res.errors.empty())
            return res;

        if (! root->isObject())
        {
            res.errors.push_back ({ file, "$", "Expected JSON object for theme pack." });
            return res;
        }

        for (const auto& [k, _] : std::get<JsonObject> (root->data))
        {
            if (k != "format" && k != "schemaVersion" && k != "name" && k != "description" && k != "creator" && k != "themes")
                res.errors.push_back ({ file, k, "Unknown field '" + k + "' in theme pack." });
        }

        ThemePackDocument pack;
        if (const auto* f = root->find ("format"))
        {
            if (! f->isString() || std::get<std::string> (f->data) != kPackFormat)
                res.errors.push_back ({ file, "format", std::string ("Expected format '") + kPackFormat + "'." });
        }
        else
            res.errors.push_back ({ file, "format", "Missing required field 'format'." });

        if (const auto* sv = root->find ("schemaVersion"))
        {
            if (! sv->isNumber() || ! std::get<JsonValue::Number> (sv->data).isInteger)
                res.errors.push_back ({ file, "schemaVersion", "schemaVersion must be an integer." });
            else if (std::get<JsonValue::Number> (sv->data).intValue != kSchemaVersion)
            {
                res.unsupportedVersion = true;
                res.errors.push_back ({ file, "schemaVersion", "Unsupported pack schemaVersion." });
            }
        }
        else
            res.errors.push_back ({ file, "schemaVersion", "Missing required field 'schemaVersion'." });

        auto readOptMeta = [&] (const char* field, std::size_t maxCp, std::string& dest) {
            if (const auto* v = root->find (field))
            {
                if (! v->isString())
                    res.errors.push_back ({ file, field, std::string (field) + " must be a string." });
                else
                {
                    const auto& raw = std::get<std::string> (v->data);
                    const auto info = inspectUtf8 (raw);
                    if (! info.valid || info.hasControlChar || info.codePoints > maxCp)
                        res.errors.push_back ({ file, field, std::string (field) + " has invalid characters or exceeds length limit." });
                    else
                        dest = trimAscii (raw);
                }
            }
        };
        readOptMeta ("name", kMaxNameCodePoints, pack.name);
        readOptMeta ("description", kMaxDescriptionCodePoints, pack.description);
        readOptMeta ("creator", kMaxCreatorCodePoints, pack.creator);

        const auto* themesVal = root->find ("themes");
        if (themesVal == nullptr || ! themesVal->isArray())
        {
            res.errors.push_back ({ file, "themes", "Missing or invalid 'themes' array." });
            return res;
        }
        const auto& arr = std::get<JsonArray> (themesVal->data);
        if (arr.size() > kMaxPackThemes)
        {
            res.errors.push_back ({ file, "themes", "Theme pack exceeds the maximum of 100 entries." });
            return res;
        }

        std::set<std::string> seenIds;
        bool anyEntryError = false;
        for (std::size_t i = 0; i < arr.size(); ++i)
        {
            PackEntryResult entry;
            entry.index = static_cast<int> (i);
            const std::string prefix = "themes[" + std::to_string (i) + "]";
            bool entryUnsupported = false;
            auto doc = decodeThemeObject (arr[i], fileName, prefix, entry.errors, entryUnsupported);
            if (entryUnsupported)
                res.unsupportedVersion = true;
            if (doc)
            {
                entry.contrast = validateContrast (doc->colours);
                if (! seenIds.insert (doc->id).second)
                {
                    entry.duplicateId = true;
                    entry.errors.push_back ({ file, prefix + ".id", "Duplicate theme ID '" + doc->id + "' inside pack." });
                }
                entry.theme = std::move (*doc);
            }
            if (! entry.errors.empty())
            {
                anyEntryError = true;
                for (const auto& e : entry.errors)
                    res.errors.push_back (e);
            }
            else if (entry.theme)
                pack.themes.push_back (*entry.theme);
            res.entries.push_back (std::move (entry));
        }

        if (! anyEntryError && res.errors.empty())
            res.pack = std::move (pack);
        return res;
    }

    ParseLegacyReferenceResult parseLegacyReferenceJson (std::string_view utf8,
                                                         const std::vector<ThemeDocument>& factoryLooks,
                                                         std::string_view fileName)
    {
        ParseLegacyReferenceResult res;
        const std::string file (fileName);
        if (utf8.size() > kMaxPackBytes)
        {
            res.errors.push_back ({ file, "$", "Reference file exceeds the 8 MiB safety limit." });
            return res;
        }
        StrictJsonParser parser (utf8, file, res.errors);
        const auto root = parser.parseRoot();
        if (! root || ! res.errors.empty())
            return res;

        if (! root->isObject())
        {
            res.errors.push_back ({ file, "$", "Expected JSON object." });
            return res;
        }

        // Recognize exact earlier root format: "Mr Music Studio built-in Looks reference"
        const auto* fmt = root->find ("format");
        if (fmt == nullptr || ! fmt->isString() || std::get<std::string> (fmt->data) != kLegacyReferenceFormat)
        {
            res.errors.push_back ({ file, "format",
                                    "Unrecognized theme file layout. Expected format 'mr-music-studio.theme', "
                                    "'mr-music-studio.theme-pack', or legacy '" + std::string (kLegacyReferenceFormat) + "'." });
            return res;
        }

        const auto* looksVal = root->find ("looks");
        if (looksVal == nullptr || ! looksVal->isArray())
        {
            res.errors.push_back ({ file, "looks", "Legacy reference file is missing its 'looks' array." });
            return res;
        }

        const auto& arr = std::get<JsonArray> (looksVal->data);
        if (arr.size() > kMaxPackThemes)
        {
            res.errors.push_back ({ file, "looks", "Legacy reference exceeds maximum of 100 entries." });
            return res;
        }

        for (std::size_t i = 0; i < arr.size(); ++i)
        {
            const std::string prefix = "looks[" + std::to_string (i) + "]";
            if (! arr[i].isObject())
            {
                res.errors.push_back ({ file, prefix, "Each legacy look entry must be a JSON object." });
                continue;
            }
            const auto& obj = arr[i];
            LegacyReferenceEntry entry;
            entry.index = static_cast<int> (i);

            ThemeDocument doc;
            doc.format = kThemeFormat;
            doc.schemaVersion = kSchemaVersion;
            doc.revision = 1;

            if (const auto* idVal = obj.find ("id"); idVal != nullptr && idVal->isString())
                entry.originalId = std::get<std::string> (idVal->data);
            else
            {
                res.errors.push_back ({ file, prefix + ".id", "Missing string 'id'." });
                continue;
            }
            if (isDangerousPath (entry.originalId))
            {
                res.errors.push_back ({ file, prefix + ".id", "Dangerous legacy look ID." });
                continue;
            }
            doc.id = entry.originalId;

            if (const auto* nm = obj.find ("name"); nm != nullptr && nm->isString())
                doc.name = trimAscii (std::get<std::string> (nm->data));
            else
            {
                res.errors.push_back ({ file, prefix + ".name", "Missing string 'name'." });
                continue;
            }

            if (const auto* d = obj.find ("description"); d != nullptr && d->isString())
                doc.description = trimAscii (std::get<std::string> (d->data));
            else if (const auto* m = obj.find ("mood"); m != nullptr && m->isString())
                doc.description = trimAscii (std::get<std::string> (m->data));

            if (const auto* dk = obj.find ("dark"); dk != nullptr && dk->isBool())
                doc.dark = std::get<bool> (dk->data);
            else
                res.errors.push_back ({ file, prefix + ".dark", "Missing boolean 'dark'." });

            if (const auto* ed = obj.find ("editorialHeadings"); ed != nullptr && ed->isBool())
                doc.editorialHeadings = std::get<bool> (ed->data);

            if (const auto* rad = obj.find ("radius"); rad != nullptr && rad->isNumber())
                doc.radius = std::clamp (std::get<JsonValue::Number> (rad->data).value, 0.0, kMaxRadius);
            if (const auto* rs = obj.find ("radiusSmall"); rs != nullptr && rs->isNumber())
                doc.radiusSmall = std::clamp (std::get<JsonValue::Number> (rs->data).value, 0.0, doc.radius);

            // Match against registered factory looks to restore glow and compare colours
            const ThemeDocument* matchedFactory = nullptr;
            for (const auto& f : factoryLooks)
                if (f.id == entry.originalId)
                    matchedFactory = &f;

            if (const auto* gl = obj.find ("glow"); gl != nullptr && gl->isBool())
                doc.glow = std::get<bool> (gl->data);
            else
            {
                doc.glow = (matchedFactory != nullptr) ? matchedFactory->glow : (entry.originalId == "afterglow");
                entry.glowRestored = doc.glow;
            }

            const auto* cols = obj.find ("colours");
            if (cols == nullptr) cols = obj.find ("colors");
            if (cols == nullptr || ! cols->isObject())
            {
                res.errors.push_back ({ file, prefix + ".colours", "Missing 'colours' object in legacy look." });
                continue;
            }
            bool colErr = false;
            for (const auto& [k, v] : std::get<JsonObject> (cols->data))
            {
                if (! v.isString())
                {
                    res.errors.push_back ({ file, prefix + ".colours." + k, "Colour must be a hex string." });
                    colErr = true;
                    continue;
                }
                const bool allowAlpha = (k == "accentSoft");
                const auto parsed = parseFileHex (std::get<std::string> (v.data), allowAlpha);
                if (! parsed)
                {
                    res.errors.push_back ({ file, prefix + ".colours." + k, "Invalid hex colour." });
                    colErr = true;
                    continue;
                }
                doc.colours[k] = *parsed;
            }
            for (const char* req : kTokens)
            {
                if (doc.colours.count (req) == 0)
                {
                    res.errors.push_back ({ file, prefix + ".colours." + req, std::string ("Missing required colour token '") + req + "'." });
                    colErr = true;
                }
            }
            if (colErr)
                continue;

            entry.contrast = validateContrast (doc.colours);
            entry.matchedFactoryId = (matchedFactory != nullptr) || isReservedFactoryId (entry.originalId);
            if (matchedFactory != nullptr)
            {
                entry.identicalToFactory = (doc.dark == matchedFactory->dark
                                            && doc.editorialHeadings == matchedFactory->editorialHeadings
                                            && doc.glow == matchedFactory->glow
                                            && std::abs (doc.radius - matchedFactory->radius) < 1e-6
                                            && std::abs (doc.radiusSmall - matchedFactory->radiusSmall) < 1e-6
                                            && doc.colours == matchedFactory->colours);
            }
            entry.theme = std::move (doc);
            res.entries.push_back (std::move (entry));
        }

        return res;
    }

    ParseSnapshotResult parseSnapshotJson (std::string_view utf8, std::string_view fileName)
    {
        ParseSnapshotResult res;
        const std::string file (fileName);
        if (utf8.size() > kMaxLookBytes)
        {
            res.errors.push_back ({ file, "$", "Snapshot file exceeds the 128 KiB safety limit." });
            return res;
        }
        StrictJsonParser parser (utf8, file, res.errors);
        const auto root = parser.parseRoot();
        if (! root || ! res.errors.empty())
            return res;

        if (! root->isObject())
        {
            res.errors.push_back ({ file, "$", "Expected JSON object for current-look snapshot." });
            return res;
        }

        for (const auto& [k, _] : std::get<JsonObject> (root->data))
            if (k != "format" && k != "schemaVersion" && k != "generation" && k != "theme")
                res.errors.push_back ({ file, k, "Unexpected field '" + k + "' in current-look snapshot." });

        CurrentLookSnapshot snap;
        if (const auto* f = root->find ("format"))
        {
            if (! f->isString() || std::get<std::string> (f->data) != kSnapshotFormat)
                res.errors.push_back ({ file, "format", std::string ("Expected format '") + kSnapshotFormat + "'." });
        }
        else
            res.errors.push_back ({ file, "format", "Missing required field 'format'." });

        if (const auto* sv = root->find ("schemaVersion"))
        {
            if (! sv->isNumber() || ! std::get<JsonValue::Number> (sv->data).isInteger)
                res.errors.push_back ({ file, "schemaVersion", "schemaVersion must be an integer." });
            else if (std::get<JsonValue::Number> (sv->data).intValue != kSchemaVersion)
            {
                res.unsupportedVersion = true;
                res.errors.push_back ({ file, "schemaVersion", "Unsupported snapshot schemaVersion." });
            }
        }
        else
            res.errors.push_back ({ file, "schemaVersion", "Missing required field 'schemaVersion'." });

        if (const auto* gen = root->find ("generation"))
        {
            if (! gen->isNumber() || ! std::get<JsonValue::Number> (gen->data).isInteger
                || std::get<JsonValue::Number> (gen->data).intValue < 1)
                res.errors.push_back ({ file, "generation", "generation must be a positive integer." });
            else
                snap.generation = std::get<JsonValue::Number> (gen->data).intValue;
        }
        else
            res.errors.push_back ({ file, "generation", "Missing required field 'generation'." });

        if (const auto* themeVal = root->find ("theme"))
        {
            auto doc = decodeThemeObject (*themeVal, fileName, "theme", res.errors, res.unsupportedVersion);
            if (doc)
            {
                res.contrast = validateContrast (doc->colours);
                snap.theme = std::move (*doc);
            }
        }
        else
            res.errors.push_back ({ file, "theme", "Missing required object 'theme'." });

        if (res.errors.empty())
            res.snapshot = std::move (snap);
        return res;
    }

    // ---------------------------------------------------------------------- serializers
    std::string serializeThemeJson (const ThemeDocument& doc)
    {
        std::string out;
        out.reserve (2048);
        appendThemeJson (out, doc, 0);
        out += "\n";
        return out;
    }

    std::string serializeThemePackJson (const ThemePackDocument& pack)
    {
        std::string out;
        out.reserve (pack.themes.size() * 2048 + 256);
        out += "{\n";
        out += "  \"format\": " + jsonEscape (kPackFormat) + ",\n";
        out += "  \"schemaVersion\": " + std::to_string (kSchemaVersion) + ",\n";
        if (! pack.name.empty())
            out += "  \"name\": " + jsonEscape (pack.name) + ",\n";
        if (! pack.description.empty())
            out += "  \"description\": " + jsonEscape (pack.description) + ",\n";
        if (! pack.creator.empty())
            out += "  \"creator\": " + jsonEscape (pack.creator) + ",\n";
        out += "  \"themes\": [\n";
        for (std::size_t i = 0; i < pack.themes.size(); ++i)
        {
            out += "    ";
            appendThemeJson (out, pack.themes[i], 4);
            if (i + 1 < pack.themes.size())
                out += ",";
            out += "\n";
        }
        out += "  ]\n";
        out += "}\n";
        return out;
    }

    std::string serializeSnapshotJson (const CurrentLookSnapshot& snapshot)
    {
        std::string out;
        out.reserve (2200);
        out += "{\n";
        out += "  \"format\": " + jsonEscape (kSnapshotFormat) + ",\n";
        out += "  \"schemaVersion\": " + std::to_string (kSchemaVersion) + ",\n";
        out += "  \"generation\": " + std::to_string (std::max<std::int64_t> (1, snapshot.generation)) + ",\n";
        out += "  \"theme\": ";
        appendThemeJson (out, snapshot.theme, 2);
        out += "\n}\n";
        return out;
    }

    // ---------------------------------------------------------------------- canonical equality & hashing
    bool canonicalContentEqual (const ThemeDocument& a, const ThemeDocument& b) noexcept
    {
        return a.name == b.name
            && a.description == b.description
            && a.creator == b.creator
            && a.tags == b.tags
            && a.dark == b.dark
            && a.editorialHeadings == b.editorialHeadings
            && a.glow == b.glow
            && std::abs (a.radius - b.radius) < 1e-6
            && std::abs (a.radiusSmall - b.radiusSmall) < 1e-6
            && a.colours == b.colours;
    }

    std::string hashBytesHex (std::string_view bytes)
    {
        const std::uint64_t h = fnv1a64 (bytes);
        char buf[20];
        std::snprintf (buf, sizeof (buf), "%016llx", static_cast<unsigned long long> (h));
        return buf;
    }

    std::string contentFingerprint (const ThemeDocument& doc)
    {
        // Canonical string independent of ID, revision, formatting, or key order.
        ThemeDocument copy = doc;
        copy.id = "canonical";
        copy.revision = 1;
        return hashBytesHex (serializeThemeJson (copy));
    }
}
