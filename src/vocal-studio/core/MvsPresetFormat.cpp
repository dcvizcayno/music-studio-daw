#include "MvsPresetFormat.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <variant>

namespace ms::mvs
{
    namespace
    {
        struct JsonValue;
        using JsonObject = std::map<std::string, JsonValue>;
        using JsonArray  = std::vector<JsonValue>;

        struct JsonValue
        {
            std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject> data = nullptr;

            [[nodiscard]] bool isObject() const noexcept { return std::holds_alternative<JsonObject> (data); }
            [[nodiscard]] bool isArray()  const noexcept { return std::holds_alternative<JsonArray> (data); }
            [[nodiscard]] bool isString() const noexcept { return std::holds_alternative<std::string> (data); }
            [[nodiscard]] bool isNumber() const noexcept { return std::holds_alternative<double> (data); }
            [[nodiscard]] bool isBool()   const noexcept { return std::holds_alternative<bool> (data); }

            [[nodiscard]] const JsonObject& asObject() const { return std::get<JsonObject> (data); }
            [[nodiscard]] const JsonArray&  asArray()  const { return std::get<JsonArray> (data); }
            [[nodiscard]] const std::string& asString() const { return std::get<std::string> (data); }
            [[nodiscard]] double asNumber() const { return std::get<double> (data); }
            [[nodiscard]] bool asBool() const { return std::get<bool> (data); }
        };

        class JsonParser
        {
        public:
            explicit JsonParser (std::string_view src) noexcept : s (src) {}

            bool parse (JsonValue& out)
            {
                skipWs();
                if (! parseValue (out, 0))
                    return false;
                skipWs();
                return pos == s.size();
            }

        private:
            std::string_view s;
            size_t pos = 0;

            void skipWs() noexcept
            {
                while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n'))
                    ++pos;
            }

            bool parseValue (JsonValue& out, int depth)
            {
                if (depth > 32 || pos >= s.size())
                    return false;
                skipWs();
                if (pos >= s.size())
                    return false;
                const char c = s[pos];
                if (c == '{') return parseObject (out, depth + 1);
                if (c == '[') return parseArray (out, depth + 1);
                if (c == '"')
                {
                    std::string str;
                    if (! parseString (str))
                        return false;
                    out.data = std::move (str);
                    return true;
                }
                if (c == 't' && s.substr (pos, 4) == "true")  { pos += 4; out.data = true; return true; }
                if (c == 'f' && s.substr (pos, 5) == "false") { pos += 5; out.data = false; return true; }
                if (c == 'n' && s.substr (pos, 4) == "null")  { pos += 4; out.data = nullptr; return true; }
                if (c == '-' || (c >= '0' && c <= '9')) return parseNumber (out);
                return false;
            }

            bool parseObject (JsonValue& out, int depth)
            {
                ++pos; // '{'
                JsonObject obj;
                skipWs();
                if (pos < s.size() && s[pos] == '}')
                {
                    ++pos;
                    out.data = std::move (obj);
                    return true;
                }
                while (pos < s.size())
                {
                    skipWs();
                    if (pos >= s.size() || s[pos] != '"')
                        return false;
                    std::string key;
                    if (! parseString (key))
                        return false;
                    skipWs();
                    if (pos >= s.size() || s[pos] != ':')
                        return false;
                    ++pos;
                    JsonValue val;
                    if (! parseValue (val, depth))
                        return false;
                    obj[std::move (key)] = std::move (val);
                    skipWs();
                    if (pos < s.size() && s[pos] == ',')
                    {
                        ++pos;
                        continue;
                    }
                    if (pos < s.size() && s[pos] == '}')
                    {
                        ++pos;
                        out.data = std::move (obj);
                        return true;
                    }
                    return false;
                }
                return false;
            }

            bool parseArray (JsonValue& out, int depth)
            {
                ++pos; // '['
                JsonArray arr;
                skipWs();
                if (pos < s.size() && s[pos] == ']')
                {
                    ++pos;
                    out.data = std::move (arr);
                    return true;
                }
                while (pos < s.size())
                {
                    JsonValue val;
                    if (! parseValue (val, depth))
                        return false;
                    arr.push_back (std::move (val));
                    skipWs();
                    if (pos < s.size() && s[pos] == ',')
                    {
                        ++pos;
                        continue;
                    }
                    if (pos < s.size() && s[pos] == ']')
                    {
                        ++pos;
                        out.data = std::move (arr);
                        return true;
                    }
                    return false;
                }
                return false;
            }

            bool parseString (std::string& out)
            {
                if (pos >= s.size() || s[pos] != '"')
                    return false;
                ++pos;
                out.clear();
                while (pos < s.size())
                {
                    const unsigned char c = static_cast<unsigned char> (s[pos++]);
                    if (c == '"')
                        return true;
                    if (c < 0x20 || c > 0x7E)
                        return false;
                    if (c == '\\')
                    {
                        if (pos >= s.size())
                            return false;
                        const char esc = s[pos++];
                        switch (esc)
                        {
                            case '"':  out.push_back ('"'); break;
                            case '\\': out.push_back ('\\'); break;
                            case '/':  out.push_back ('/'); break;
                            case 'b':  out.push_back ('\b'); break;
                            case 'f':  out.push_back ('\f'); break;
                            case 'n':  out.push_back ('\n'); break;
                            case 'r':  out.push_back ('\r'); break;
                            case 't':  out.push_back ('\t'); break;
                            default: return false;
                        }
                    }
                    else
                    {
                        out.push_back (static_cast<char> (c));
                    }
                }
                return false;
            }

            bool parseNumber (JsonValue& out)
            {
                const size_t start = pos;
                if (pos < s.size() && s[pos] == '-') ++pos;
                if (pos >= s.size() || ! std::isdigit (static_cast<unsigned char> (s[pos])))
                    return false;
                while (pos < s.size() && std::isdigit (static_cast<unsigned char> (s[pos]))) ++pos;
                if (pos < s.size() && s[pos] == '.')
                {
                    ++pos;
                    if (pos >= s.size() || ! std::isdigit (static_cast<unsigned char> (s[pos])))
                        return false;
                    while (pos < s.size() && std::isdigit (static_cast<unsigned char> (s[pos]))) ++pos;
                }
                if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E'))
                {
                    ++pos;
                    if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
                    if (pos >= s.size() || ! std::isdigit (static_cast<unsigned char> (s[pos])))
                        return false;
                    while (pos < s.size() && std::isdigit (static_cast<unsigned char> (s[pos]))) ++pos;
                }
                const std::string token (s.substr (start, pos - start));
                char* endPtr = nullptr;
                const double val = std::strtod (token.c_str(), &endPtr);
                if (endPtr == token.c_str() || ! std::isfinite (val))
                    return false;
                out.data = val;
                return true;
            }
        };

        std::string escapeJson (std::string_view in)
        {
            std::string out;
            out.reserve (in.size() + 8);
            out.push_back ('"');
            for (unsigned char c : in)
            {
                if (c == '"')       out += "\\\"";
                else if (c == '\\') out += "\\\\";
                else if (c == '\n') out += "\\n";
                else if (c == '\r') out += "\\r";
                else if (c == '\t') out += "\\t";
                else if (c >= 0x20 && c <= 0x7E) out.push_back (static_cast<char> (c));
            }
            out.push_back ('"');
            return out;
        }

        std::string formatFloat (float v)
        {
            if (! std::isfinite (v))
                return "0";
            char buf[32];
            std::snprintf (buf, sizeof (buf), "%.6g", static_cast<double> (v));
            return std::string (buf);
        }

        bool containsForbiddenPortablePattern (std::string_view s) noexcept
        {
            if (s.find ("..") != std::string_view::npos) return true;
            if (s.find ("file://") != std::string_view::npos) return true;
            if (s.find ("http://") != std::string_view::npos) return true;
            if (s.find ("https://") != std::string_view::npos) return true;
            if (s.find (":\\") != std::string_view::npos) return true;
            if (s.find ("/Users/") != std::string_view::npos) return true;
            if (s.find ("C:/") != std::string_view::npos || s.find ("c:/") != std::string_view::npos) return true;
            return false;
        }
    }

    bool isSafePortableString (std::string_view text) noexcept
    {
        for (unsigned char c : text)
        {
            if (c == '\n' || c == '\r' || c == '\t')
                continue;
            if (c < 0x20 || c > 0x7E)
                return false;
        }
        return ! containsForbiddenPortablePattern (text);
    }

    std::string sanitizePortableMetadata (std::string_view text, size_t maxLen)
    {
        std::string out;
        out.reserve (std::min (text.size(), maxLen));
        for (unsigned char c : text)
        {
            if (out.size() >= maxLen)
                break;
            if (c >= 0x20 && c <= 0x7E)
                out.push_back (static_cast<char> (c));
        }
        if (containsForbiddenPortablePattern (out))
            return {};
        return out;
    }

    std::string encodePresetJson (const PresetFileData& preset)
    {
        std::ostringstream os;
        os << "{\n";
        os << "  \"format\": \"mvpreset\",\n";
        os << "  \"schemaVersion\": " << presetSchemaVersion << ",\n";
        os << "  \"product\": " << escapeJson (productName) << ",\n";
        os << "  \"id\": " << escapeJson (sanitizePortableMetadata (preset.id, 64)) << ",\n";
        os << "  \"name\": " << escapeJson (sanitizePortableMetadata (preset.name, 128)) << ",\n";
        os << "  \"role\": " << escapeJson (sanitizePortableMetadata (preset.role, 64)) << ",\n";
        os << "  \"collection\": " << escapeJson (sanitizePortableMetadata (preset.collection, 64)) << ",\n";
        os << "  \"author\": " << escapeJson (sanitizePortableMetadata (preset.author, 64)) << ",\n";
        os << "  \"description\": " << escapeJson (sanitizePortableMetadata (preset.description, 256)) << ",\n";
        os << "  \"favorite\": " << (preset.favorite ? "true" : "false") << ",\n";

        os << "  \"tags\": [";
        for (size_t i = 0; i < preset.tags.size(); ++i)
        {
            if (i > 0) os << ", ";
            os << escapeJson (sanitizePortableMetadata (preset.tags[i], 32));
        }
        os << "],\n";

        os << "  \"outerParams\": [";
        const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
        for (int i = 0; i < outerParamCount; ++i)
        {
            if (i > 0) os << ", ";
            float v = preset.outerParams[static_cast<size_t> (i)];
            if (i < static_cast<int> (dspSpecs.size()))
                v = std::clamp (v, dspSpecs[static_cast<size_t> (i)].min, dspSpecs[static_cast<size_t> (i)].max);
            os << formatFloat (v);
        }
        os << "],\n";

        os << "  \"rackState\": " << escapeJson (ms::dsp::mrVocalStudio::encodeState (preset.rackState)) << ",\n";

        os << "  \"assignableMap\": [\n";
        for (int i = 0; i < assignSlotCount; ++i)
        {
            const auto& b = preset.assignableMap[static_cast<size_t> (i)];
            os << "    {\"childId\": " << escapeJson (sanitizePortableMetadata (b.childId, 64))
               << ", \"paramId\": " << escapeJson (sanitizePortableMetadata (b.paramId, 64))
               << ", \"min\": " << formatFloat (b.minValue)
               << ", \"max\": " << formatFloat (b.maxValue) << "}";
            if (i + 1 < assignSlotCount) os << ",";
            os << "\n";
        }
        os << "  ]\n";
        os << "}\n";
        return os.str();
    }

    bool decodePresetJson (std::string_view jsonText, PresetFileData& out, std::string* errorOut)
    {
        auto fail = [&] (const char* msg) -> bool
        {
            if (errorOut) *errorOut = msg;
            return false;
        };

        if (jsonText.empty() || jsonText.size() > maxPresetFileBytes)
            return fail ("Preset file is empty or exceeds maximum allowed size (128 KB).");

        if (! isSafePortableString (jsonText))
            return fail ("Preset contains non-ASCII characters or forbidden path/URL patterns.");

        JsonValue root;
        JsonParser parser (jsonText);
        if (! parser.parse (root) || ! root.isObject())
            return fail ("Malformed preset JSON.");

        const auto& obj = root.asObject();

        const auto fmtIt = obj.find ("format");
        if (fmtIt == obj.end() || ! fmtIt->second.isString() || fmtIt->second.asString() != "mvpreset")
            return fail ("Missing or invalid preset format identifier.");

        const auto verIt = obj.find ("schemaVersion");
        if (verIt == obj.end() || ! verIt->second.isNumber())
            return fail ("Missing preset schemaVersion.");
        const int ver = static_cast<int> (std::lround (verIt->second.asNumber()));
        if (ver < 1 || ver > presetSchemaVersion)
            return fail ("Unsupported preset schemaVersion.");

        PresetFileData candidate {};
        candidate.schemaVersion = ver;

        auto readStr = [&] (const char* key, std::string& dst, size_t maxLen)
        {
            const auto it = obj.find (key);
            if (it != obj.end() && it->second.isString())
                dst = sanitizePortableMetadata (it->second.asString(), maxLen);
        };

        readStr ("id", candidate.id, 64);
        readStr ("name", candidate.name, 128);
        readStr ("role", candidate.role, 64);
        readStr ("collection", candidate.collection, 64);
        readStr ("author", candidate.author, 64);
        readStr ("description", candidate.description, 256);

        if (const auto favIt = obj.find ("favorite"); favIt != obj.end() && favIt->second.isBool())
            candidate.favorite = favIt->second.asBool();

        if (const auto tagsIt = obj.find ("tags"); tagsIt != obj.end() && tagsIt->second.isArray())
        {
            for (const auto& t : tagsIt->second.asArray())
            {
                if (t.isString() && candidate.tags.size() < 16)
                    candidate.tags.push_back (sanitizePortableMetadata (t.asString(), 32));
            }
        }

        const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
        for (int i = 0; i < outerParamCount && i < static_cast<int> (dspSpecs.size()); ++i)
            candidate.outerParams[static_cast<size_t> (i)] = dspSpecs[static_cast<size_t> (i)].defaultValue;

        const auto paramsIt = obj.find ("outerParams");
        if (paramsIt == obj.end() || ! paramsIt->second.isArray())
            return fail ("Missing outerParams array.");
        const auto& arr = paramsIt->second.asArray();
        if (static_cast<int> (arr.size()) != outerParamCount)
            return fail ("Invalid outerParams length.");
        for (int i = 0; i < outerParamCount; ++i)
        {
            if (! arr[static_cast<size_t> (i)].isNumber())
                return fail ("Non-numeric value in outerParams.");
            float v = static_cast<float> (arr[static_cast<size_t> (i)].asNumber());
            if (! std::isfinite (v))
                return fail ("Non-finite value in outerParams.");
            if (i < static_cast<int> (dspSpecs.size()))
                v = std::clamp (v, dspSpecs[static_cast<size_t> (i)].min, dspSpecs[static_cast<size_t> (i)].max);
            candidate.outerParams[static_cast<size_t> (i)] = v;
        }

        const auto rackIt = obj.find ("rackState");
        if (rackIt == obj.end() || ! rackIt->second.isString())
            return fail ("Missing rackState blob.");
        std::string rackErr;
        if (! ms::dsp::mrVocalStudio::decodeState (rackIt->second.asString(), candidate.rackState, &rackErr))
        {
            if (errorOut) *errorOut = rackErr.empty() ? "Invalid rackState blob." : rackErr;
            return false;
        }

        if (const auto mapIt = obj.find ("assignableMap"); mapIt != obj.end() && mapIt->second.isArray())
        {
            const auto& mapArr = mapIt->second.asArray();
            for (int i = 0; i < assignSlotCount && i < static_cast<int> (mapArr.size()); ++i)
            {
                if (! mapArr[static_cast<size_t> (i)].isObject())
                    continue;
                const auto& bo = mapArr[static_cast<size_t> (i)].asObject();
                auto& dst = candidate.assignableMap[static_cast<size_t> (i)];
                if (auto it = bo.find ("childId"); it != bo.end() && it->second.isString())
                    dst.childId = sanitizePortableMetadata (it->second.asString(), 64);
                if (auto it = bo.find ("paramId"); it != bo.end() && it->second.isString())
                    dst.paramId = sanitizePortableMetadata (it->second.asString(), 64);
                if (auto it = bo.find ("min"); it != bo.end() && it->second.isNumber())
                    dst.minValue = static_cast<float> (it->second.asNumber());
                if (auto it = bo.find ("max"); it != bo.end() && it->second.isNumber())
                    dst.maxValue = static_cast<float> (it->second.asNumber());
            }
        }

        out = std::move (candidate);
        return true;
    }

    bool writeFileAtomic (const std::filesystem::path& path, std::string_view content, std::string* errorOut)
    {
        std::error_code ec;
        const auto parent = path.parent_path();
        if (! parent.empty())
            std::filesystem::create_directories (parent, ec);

        auto tmpPath = path;
        tmpPath += ".tmp";

        {
            std::ofstream ofs (tmpPath, std::ios::binary | std::ios::trunc);
            if (! ofs)
            {
                if (errorOut) *errorOut = "Could not open temporary file for atomic write.";
                return false;
            }
            ofs.write (content.data(), static_cast<std::streamsize> (content.size()));
            ofs.flush();
            if (! ofs.good())
            {
                ofs.close();
                std::filesystem::remove (tmpPath, ec);
                if (errorOut) *errorOut = "Failed writing temporary file.";
                return false;
            }
        }

        std::filesystem::rename (tmpPath, path, ec);
        if (ec)
        {
            // On Windows, rename fails if target exists in some std::filesystem implementations
            std::error_code rmEc;
            std::filesystem::remove (path, rmEc);
            ec.clear();
            std::filesystem::rename (tmpPath, path, ec);
            if (ec)
            {
                std::filesystem::remove (tmpPath, rmEc);
                if (errorOut) *errorOut = "Atomic rename failed: " + ec.message();
                return false;
            }
        }
        return true;
    }

    bool readFileBounded (const std::filesystem::path& path, size_t maxBytes, std::string& out, std::string* errorOut)
    {
        std::error_code ec;
        const auto sz = std::filesystem::file_size (path, ec);
        if (ec)
        {
            if (errorOut) *errorOut = "File does not exist or cannot be inspected.";
            return false;
        }
        if (sz == 0 || sz > maxBytes)
        {
            if (errorOut) *errorOut = "File is empty or exceeds size limit.";
            return false;
        }

        std::ifstream ifs (path, std::ios::binary);
        if (! ifs)
        {
            if (errorOut) *errorOut = "Failed to open file for reading.";
            return false;
        }

        std::string buf (static_cast<size_t> (sz), '\0');
        ifs.read (buf.data(), static_cast<std::streamsize> (sz));
        if (! ifs)
        {
            if (errorOut) *errorOut = "Failed to read file contents.";
            return false;
        }
        out = std::move (buf);
        return true;
    }

    bool savePresetFile (const std::filesystem::path& path, const PresetFileData& preset, std::string* errorOut)
    {
        return writeFileAtomic (path, encodePresetJson (preset), errorOut);
    }

    bool loadPresetFile (const std::filesystem::path& path, PresetFileData& out, std::string* errorOut)
    {
        std::string text;
        if (! readFileBounded (path, maxPresetFileBytes, text, errorOut))
            return false;
        return decodePresetJson (text, out, errorOut);
    }
}
