#include "MvsSessionFormat.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>
#include <variant>

namespace ms::mvs
{
    namespace
    {
        struct SJsonValue;
        using SJsonObject = std::map<std::string, SJsonValue>;
        using SJsonArray  = std::vector<SJsonValue>;

        struct SJsonValue
        {
            std::variant<std::nullptr_t, bool, double, std::string, SJsonArray, SJsonObject> data = nullptr;

            [[nodiscard]] bool isObject() const noexcept { return std::holds_alternative<SJsonObject> (data); }
            [[nodiscard]] bool isArray()  const noexcept { return std::holds_alternative<SJsonArray> (data); }
            [[nodiscard]] bool isString() const noexcept { return std::holds_alternative<std::string> (data); }
            [[nodiscard]] bool isNumber() const noexcept { return std::holds_alternative<double> (data); }
            [[nodiscard]] bool isBool()   const noexcept { return std::holds_alternative<bool> (data); }

            [[nodiscard]] const SJsonObject& asObject() const { return std::get<SJsonObject> (data); }
            [[nodiscard]] const SJsonArray&  asArray()  const { return std::get<SJsonArray> (data); }
            [[nodiscard]] const std::string& asString() const { return std::get<std::string> (data); }
            [[nodiscard]] double asNumber() const { return std::get<double> (data); }
            [[nodiscard]] bool asBool() const { return std::get<bool> (data); }
        };

        class SJsonParser
        {
        public:
            explicit SJsonParser (std::string_view src) noexcept : s (src) {}

            bool parse (SJsonValue& out)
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

            bool parseValue (SJsonValue& out, int depth)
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

            bool parseObject (SJsonValue& out, int depth)
            {
                ++pos;
                SJsonObject obj;
                skipWs();
                if (pos < s.size() && s[pos] == '}') { ++pos; out.data = std::move (obj); return true; }
                while (pos < s.size())
                {
                    skipWs();
                    if (pos >= s.size() || s[pos] != '"') return false;
                    std::string key;
                    if (! parseString (key)) return false;
                    skipWs();
                    if (pos >= s.size() || s[pos] != ':') return false;
                    ++pos;
                    SJsonValue val;
                    if (! parseValue (val, depth)) return false;
                    obj[std::move (key)] = std::move (val);
                    skipWs();
                    if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                    if (pos < s.size() && s[pos] == '}') { ++pos; out.data = std::move (obj); return true; }
                    return false;
                }
                return false;
            }

            bool parseArray (SJsonValue& out, int depth)
            {
                ++pos;
                SJsonArray arr;
                skipWs();
                if (pos < s.size() && s[pos] == ']') { ++pos; out.data = std::move (arr); return true; }
                while (pos < s.size())
                {
                    SJsonValue val;
                    if (! parseValue (val, depth)) return false;
                    arr.push_back (std::move (val));
                    skipWs();
                    if (pos < s.size() && s[pos] == ',') { ++pos; continue; }
                    if (pos < s.size() && s[pos] == ']') { ++pos; out.data = std::move (arr); return true; }
                    return false;
                }
                return false;
            }

            bool parseString (std::string& out)
            {
                if (pos >= s.size() || s[pos] != '"') return false;
                ++pos;
                out.clear();
                while (pos < s.size())
                {
                    const unsigned char c = static_cast<unsigned char> (s[pos++]);
                    if (c == '"') return true;
                    if (c < 0x20 || c > 0x7E) return false;
                    if (c == '\\')
                    {
                        if (pos >= s.size()) return false;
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

            bool parseNumber (SJsonValue& out)
            {
                const size_t start = pos;
                if (pos < s.size() && s[pos] == '-') ++pos;
                if (pos >= s.size() || ! std::isdigit (static_cast<unsigned char> (s[pos]))) return false;
                while (pos < s.size() && std::isdigit (static_cast<unsigned char> (s[pos]))) ++pos;
                if (pos < s.size() && s[pos] == '.')
                {
                    ++pos;
                    if (pos >= s.size() || ! std::isdigit (static_cast<unsigned char> (s[pos]))) return false;
                    while (pos < s.size() && std::isdigit (static_cast<unsigned char> (s[pos]))) ++pos;
                }
                if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E'))
                {
                    ++pos;
                    if (pos < s.size() && (s[pos] == '+' || s[pos] == '-')) ++pos;
                    if (pos >= s.size() || ! std::isdigit (static_cast<unsigned char> (s[pos]))) return false;
                    while (pos < s.size() && std::isdigit (static_cast<unsigned char> (s[pos]))) ++pos;
                }
                const std::string token (s.substr (start, pos - start));
                char* endPtr = nullptr;
                const double val = std::strtod (token.c_str(), &endPtr);
                if (endPtr == token.c_str() || ! std::isfinite (val)) return false;
                out.data = val;
                return true;
            }
        };

        std::string esc (std::string_view in)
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

        std::string fmtNum (double v)
        {
            if (! std::isfinite (v)) return "0";
            char buf[40];
            std::snprintf (buf, sizeof (buf), "%.8g", v);
            return std::string (buf);
        }

        std::string normalizeRelativeSlashes (const std::filesystem::path& p)
        {
            std::string s = p.generic_string();
            return s;
        }
    }

    SessionDocument makeDefaultSession()
    {
        SessionDocument doc {};
        const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
        for (int i = 0; i < outerParamCount && i < static_cast<int> (dspSpecs.size()); ++i)
            doc.outerParams[static_cast<size_t> (i)] = dspSpecs[static_cast<size_t> (i)].defaultValue;
        doc.rackState = ms::dsp::mrVocalStudio::defaultRackState();
        return doc;
    }

    std::string encodeSessionJson (const SessionDocument& doc)
    {
        std::ostringstream os;
        os << "{\n";
        os << "  \"format\": \"mvsession\",\n";
        os << "  \"schemaVersion\": " << sessionSchemaVersion << ",\n";
        os << "  \"product\": " << esc (productName) << ",\n";
        os << "  \"sessionName\": " << esc (doc.sessionName) << ",\n";
        os << "  \"bpm\": " << fmtNum (std::clamp (doc.bpm, 20.0, 300.0)) << ",\n";
        os << "  \"keyTonic\": " << std::clamp (doc.keyTonic, 0, 11) << ",\n";
        os << "  \"keyScale\": " << std::clamp (doc.keyScale, 0, 12) << ",\n";
        os << "  \"selectionStartSec\": " << fmtNum (std::max (0.0, doc.selectionStartSec)) << ",\n";
        os << "  \"selectionEndSec\": " << fmtNum (std::max (0.0, doc.selectionEndSec)) << ",\n";
        os << "  \"loopEnabled\": " << (doc.loopEnabled ? "true" : "false") << ",\n";
        os << "  \"recordingOffsetSamples\": " << doc.recordingOffsetSamples << ",\n";
        os << "  \"activeTakeIndex\": " << doc.activeTakeIndex << ",\n";

        os << "  \"takes\": [\n";
        for (size_t i = 0; i < doc.takes.size(); ++i)
        {
            const auto& t = doc.takes[i];
            os << "    {\"id\": " << esc (t.id)
               << ", \"name\": " << esc (t.name)
               << ", \"dryPath\": " << esc (t.dryPath)
               << ", \"processedPath\": " << esc (t.processedPath)
               << ", \"trimStartSec\": " << fmtNum (t.trimStartSec)
               << ", \"trimEndSec\": " << fmtNum (t.trimEndSec)
               << ", \"fadeInSec\": " << fmtNum (t.fadeInSec)
               << ", \"fadeOutSec\": " << fmtNum (t.fadeOutSec)
               << ", \"gainDb\": " << fmtNum (t.gainDb)
               << ", \"muted\": " << (t.muted ? "true" : "false") << "}";
            if (i + 1 < doc.takes.size()) os << ",";
            os << "\n";
        }
        os << "  ],\n";

        os << "  \"backingTrack\": {"
           << "\"path\": " << esc (doc.backingTrack.path)
           << ", \"gainDb\": " << fmtNum (doc.backingTrack.gainDb)
           << ", \"muted\": " << (doc.backingTrack.muted ? "true" : "false")
           << ", \"keySource\": " << (doc.backingTrack.keySource ? "true" : "false")
           << "},\n";

        os << "  \"lyrics\": [\n";
        for (size_t i = 0; i < doc.lyrics.size(); ++i)
        {
            const auto& l = doc.lyrics[i];
            os << "    {\"startSec\": " << fmtNum (l.startSec)
               << ", \"endSec\": " << fmtNum (l.endSec)
               << ", \"text\": " << esc (l.text) << "}";
            if (i + 1 < doc.lyrics.size()) os << ",";
            os << "\n";
        }
        os << "  ],\n";

        os << "  \"moments\": [\n";
        for (size_t i = 0; i < doc.moments.size(); ++i)
        {
            const auto& m = doc.moments[i];
            os << "    {\"kind\": " << m.kind
               << ", \"startSec\": " << fmtNum (m.startSec)
               << ", \"endSec\": " << fmtNum (m.endSec)
               << ", \"wetMix\": " << fmtNum (m.wetMix)
               << ", \"fadeMs\": " << fmtNum (m.fadeMs)
               << ", \"preRollSec\": " << fmtNum (m.preRollSec)
               << ", \"tailSec\": " << fmtNum (m.tailSec)
               << ", \"stutterDivision\": " << m.stutterDivision
               << ", \"bypassed\": " << (m.bypassed ? "true" : "false") << "}";
            if (i + 1 < doc.moments.size()) os << ",";
            os << "\n";
        }
        os << "  ],\n";

        os << "  \"outerParams\": [";
        for (int i = 0; i < outerParamCount; ++i)
        {
            if (i > 0) os << ", ";
            os << fmtNum (doc.outerParams[static_cast<size_t> (i)]);
        }
        os << "],\n";

        os << "  \"rackState\": " << esc (ms::dsp::mrVocalStudio::encodeState (doc.rackState)) << ",\n";

        os << "  \"assignableMap\": [\n";
        for (int i = 0; i < assignSlotCount; ++i)
        {
            const auto& b = doc.assignableMap[static_cast<size_t> (i)];
            os << "    {\"childId\": " << esc (b.childId)
               << ", \"paramId\": " << esc (b.paramId)
               << ", \"min\": " << fmtNum (b.minValue)
               << ", \"max\": " << fmtNum (b.maxValue) << "}";
            if (i + 1 < assignSlotCount) os << ",";
            os << "\n";
        }
        os << "  ],\n";

        os << "  \"recovery\": {"
           << "\"dirty\": " << (doc.recovery.dirty ? "true" : "false")
           << ", \"autosaveTimestampUtc\": " << esc (doc.recovery.autosaveTimestampUtc)
           << ", \"partialTakePath\": " << esc (doc.recovery.partialTakePath)
           << "}\n";
        os << "}\n";
        return os.str();
    }

    bool decodeSessionJson (std::string_view jsonText, SessionDocument& out, std::string* errorOut)
    {
        auto fail = [&] (const char* msg) -> bool
        {
            if (errorOut) *errorOut = msg;
            return false;
        };

        if (jsonText.empty() || jsonText.size() > maxSessionFileBytes)
            return fail ("Session file is empty or exceeds maximum allowed size (2 MB).");

        SJsonValue root;
        SJsonParser parser (jsonText);
        if (! parser.parse (root) || ! root.isObject())
            return fail ("Malformed session JSON.");

        const auto& obj = root.asObject();

        const auto fmtIt = obj.find ("format");
        if (fmtIt == obj.end() || ! fmtIt->second.isString() || fmtIt->second.asString() != "mvsession")
            return fail ("Missing or invalid session format identifier.");

        const auto verIt = obj.find ("schemaVersion");
        if (verIt == obj.end() || ! verIt->second.isNumber())
            return fail ("Missing session schemaVersion.");
        const int ver = static_cast<int> (std::lround (verIt->second.asNumber()));
        if (ver < 1)
            return fail ("Invalid session schemaVersion.");

        SessionDocument candidate = makeDefaultSession();
        candidate.schemaVersion = ver;
        candidate.readOnlyNewerSchema = (ver > sessionSchemaVersion);

        auto getStr = [&] (const SJsonObject& o, const char* k, std::string& dst)
        {
            if (auto it = o.find (k); it != o.end() && it->second.isString())
                dst = it->second.asString();
        };
        auto getNum = [&] (const SJsonObject& o, const char* k, double& dst)
        {
            if (auto it = o.find (k); it != o.end() && it->second.isNumber())
                dst = it->second.asNumber();
        };
        auto getInt = [&] (const SJsonObject& o, const char* k, int& dst)
        {
            if (auto it = o.find (k); it != o.end() && it->second.isNumber())
                dst = static_cast<int> (std::lround (it->second.asNumber()));
        };
        auto getBool = [&] (const SJsonObject& o, const char* k, bool& dst)
        {
            if (auto it = o.find (k); it != o.end() && it->second.isBool())
                dst = it->second.asBool();
        };

        getStr (obj, "sessionName", candidate.sessionName);
        getNum (obj, "bpm", candidate.bpm);
        candidate.bpm = std::clamp (candidate.bpm, 20.0, 300.0);
        getInt (obj, "keyTonic", candidate.keyTonic);
        candidate.keyTonic = std::clamp (candidate.keyTonic, 0, 11);
        getInt (obj, "keyScale", candidate.keyScale);
        candidate.keyScale = std::clamp (candidate.keyScale, 0, 12);
        getNum (obj, "selectionStartSec", candidate.selectionStartSec);
        getNum (obj, "selectionEndSec", candidate.selectionEndSec);
        getBool (obj, "loopEnabled", candidate.loopEnabled);
        getInt (obj, "recordingOffsetSamples", candidate.recordingOffsetSamples);
        getInt (obj, "activeTakeIndex", candidate.activeTakeIndex);

        if (auto it = obj.find ("takes"); it != obj.end() && it->second.isArray())
        {
            for (const auto& item : it->second.asArray())
            {
                if (! item.isObject()) continue;
                const auto& to = item.asObject();
                SessionTake t {};
                getStr (to, "id", t.id);
                getStr (to, "name", t.name);
                getStr (to, "dryPath", t.dryPath);
                getStr (to, "processedPath", t.processedPath);
                getNum (to, "trimStartSec", t.trimStartSec);
                getNum (to, "trimEndSec", t.trimEndSec);
                getNum (to, "fadeInSec", t.fadeInSec);
                getNum (to, "fadeOutSec", t.fadeOutSec);
                double g = 0.0;
                getNum (to, "gainDb", g);
                t.gainDb = static_cast<float> (std::clamp (g, -48.0, 24.0));
                getBool (to, "muted", t.muted);
                candidate.takes.push_back (std::move (t));
            }
        }

        if (auto it = obj.find ("backingTrack"); it != obj.end() && it->second.isObject())
        {
            const auto& bo = it->second.asObject();
            getStr (bo, "path", candidate.backingTrack.path);
            double g = -3.0;
            getNum (bo, "gainDb", g);
            candidate.backingTrack.gainDb = static_cast<float> (std::clamp (g, -60.0, 12.0));
            getBool (bo, "muted", candidate.backingTrack.muted);
            getBool (bo, "keySource", candidate.backingTrack.keySource);
        }

        if (auto it = obj.find ("lyrics"); it != obj.end() && it->second.isArray())
        {
            for (const auto& item : it->second.asArray())
            {
                if (! item.isObject()) continue;
                const auto& lo = item.asObject();
                TimedLyricLine line {};
                getNum (lo, "startSec", line.startSec);
                getNum (lo, "endSec", line.endSec);
                getStr (lo, "text", line.text);
                candidate.lyrics.push_back (std::move (line));
            }
        }

        if (auto it = obj.find ("moments"); it != obj.end() && it->second.isArray())
        {
            for (const auto& item : it->second.asArray())
            {
                if (! item.isObject()) continue;
                const auto& mo = item.asObject();
                TimedMomentItem m {};
                getInt (mo, "kind", m.kind);
                m.kind = std::clamp (m.kind, 0, ms::dsp::mrVocalStudio::momentCount - 1);
                getNum (mo, "startSec", m.startSec);
                getNum (mo, "endSec", m.endSec);
                double tmp = 0.65;
                getNum (mo, "wetMix", tmp); m.wetMix = static_cast<float> (std::clamp (tmp, 0.0, 1.0));
                tmp = 15.0;
                getNum (mo, "fadeMs", tmp); m.fadeMs = static_cast<float> (std::clamp (tmp, 0.0, 200.0));
                tmp = 0.0;
                getNum (mo, "preRollSec", tmp); m.preRollSec = static_cast<float> (std::clamp (tmp, 0.0, 4.0));
                tmp = 1.2;
                getNum (mo, "tailSec", tmp); m.tailSec = static_cast<float> (std::clamp (tmp, 0.0, 8.0));
                getInt (mo, "stutterDivision", m.stutterDivision);
                m.stutterDivision = std::clamp (m.stutterDivision, 0, 3);
                getBool (mo, "bypassed", m.bypassed);
                candidate.moments.push_back (m);
            }
        }

        if (auto it = obj.find ("outerParams"); it != obj.end() && it->second.isArray())
        {
            const auto& arr = it->second.asArray();
            const auto& dspSpecs = ms::dsp::mrVocalStudio::specs();
            for (int i = 0; i < outerParamCount && i < static_cast<int> (arr.size()); ++i)
            {
                if (! arr[static_cast<size_t> (i)].isNumber()) continue;
                float v = static_cast<float> (arr[static_cast<size_t> (i)].asNumber());
                if (i < static_cast<int> (dspSpecs.size()))
                    v = std::clamp (v, dspSpecs[static_cast<size_t> (i)].min, dspSpecs[static_cast<size_t> (i)].max);
                candidate.outerParams[static_cast<size_t> (i)] = v;
            }
        }

        if (auto it = obj.find ("rackState"); it != obj.end() && it->second.isString())
        {
            ms::dsp::mrVocalStudio::RackState decoded;
            if (ms::dsp::mrVocalStudio::decodeState (it->second.asString(), decoded))
                candidate.rackState = std::move (decoded);
            else if (! candidate.readOnlyNewerSchema)
                return fail ("Invalid rackState in session file.");
        }

        if (auto it = obj.find ("assignableMap"); it != obj.end() && it->second.isArray())
        {
            const auto& arr = it->second.asArray();
            for (int i = 0; i < assignSlotCount && i < static_cast<int> (arr.size()); ++i)
            {
                if (! arr[static_cast<size_t> (i)].isObject()) continue;
                const auto& bo = arr[static_cast<size_t> (i)].asObject();
                auto& dst = candidate.assignableMap[static_cast<size_t> (i)];
                getStr (bo, "childId", dst.childId);
                getStr (bo, "paramId", dst.paramId);
                double mn = 0.0, mx = 1.0;
                getNum (bo, "min", mn);
                getNum (bo, "max", mx);
                dst.minValue = static_cast<float> (mn);
                dst.maxValue = static_cast<float> (mx);
            }
        }

        if (auto it = obj.find ("recovery"); it != obj.end() && it->second.isObject())
        {
            const auto& ro = it->second.asObject();
            getBool (ro, "dirty", candidate.recovery.dirty);
            getStr (ro, "autosaveTimestampUtc", candidate.recovery.autosaveTimestampUtc);
            getStr (ro, "partialTakePath", candidate.recovery.partialTakePath);
        }

        out = std::move (candidate);
        return true;
    }

    bool saveSessionFile (const std::filesystem::path& path, const SessionDocument& doc, std::string* errorOut)
    {
        if (doc.readOnlyNewerSchema)
        {
            if (errorOut) *errorOut = "Session was opened read-only because it uses a newer schema version. Use Save As.";
            return false;
        }
        return writeFileAtomic (path, encodeSessionJson (doc), errorOut);
    }

    bool loadSessionFile (const std::filesystem::path& path, SessionDocument& out, std::string* errorOut)
    {
        std::string text;
        if (! readFileBounded (path, maxSessionFileBytes, text, errorOut))
            return false;
        return decodeSessionJson (text, out, errorOut);
    }

    std::filesystem::path resolveSessionMediaPath (const std::filesystem::path& sessionDir,
                                                   std::string_view storedPath)
    {
        if (storedPath.empty())
            return {};
        std::filesystem::path p (storedPath);
        if (p.is_absolute())
            return p;
        return (sessionDir / p).lexically_normal();
    }

    std::vector<MissingMediaEntry> findMissingSessionMedia (const SessionDocument& doc,
                                                            const std::filesystem::path& sessionDir)
    {
        std::vector<MissingMediaEntry> missing;
        std::error_code ec;

        for (int i = 0; i < static_cast<int> (doc.takes.size()); ++i)
        {
            const auto& t = doc.takes[static_cast<size_t> (i)];
            if (! t.dryPath.empty())
            {
                const auto resolved = resolveSessionMediaPath (sessionDir, t.dryPath);
                if (! std::filesystem::exists (resolved, ec))
                    missing.push_back ({ "take:dry", i, t.dryPath });
            }
            if (! t.processedPath.empty())
            {
                const auto resolved = resolveSessionMediaPath (sessionDir, t.processedPath);
                if (! std::filesystem::exists (resolved, ec))
                    missing.push_back ({ "take:processed", i, t.processedPath });
            }
        }

        if (! doc.backingTrack.path.empty())
        {
            const auto resolved = resolveSessionMediaPath (sessionDir, doc.backingTrack.path);
            if (! std::filesystem::exists (resolved, ec))
                missing.push_back ({ "backing", -1, doc.backingTrack.path });
        }

        return missing;
    }

    bool collectSessionMedia (SessionDocument& doc,
                              const std::filesystem::path& sessionDir,
                              std::string* errorOut)
    {
        std::error_code ec;
        const auto mediaDir = sessionDir / "media";
        std::filesystem::create_directories (mediaDir, ec);
        if (ec)
        {
            if (errorOut) *errorOut = "Could not create session media directory: " + ec.message();
            return false;
        }

        auto collectOne = [&] (std::string& storedPath) -> bool
        {
            if (storedPath.empty())
                return true;
            const auto src = resolveSessionMediaPath (sessionDir, storedPath);
            if (! std::filesystem::exists (src, ec))
                return true; // Missing files stay listed for relink

            const auto dst = mediaDir / src.filename();
            std::error_code eqEc;
            if (! std::filesystem::equivalent (src, dst, eqEc))
            {
                std::filesystem::copy_file (src, dst, std::filesystem::copy_options::overwrite_existing, ec);
                if (ec)
                {
                    if (errorOut) *errorOut = "Failed to copy media file: " + ec.message();
                    return false;
                }
            }
            storedPath = normalizeRelativeSlashes (std::filesystem::path ("media") / src.filename());
            return true;
        };

        for (auto& t : doc.takes)
        {
            if (! collectOne (t.dryPath)) return false;
            if (! collectOne (t.processedPath)) return false;
        }
        if (! collectOne (doc.backingTrack.path)) return false;
        return true;
    }
}
