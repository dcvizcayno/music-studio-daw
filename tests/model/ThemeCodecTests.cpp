#include <ms/model/Harmony.h>
#include <ms/model/Palette.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <string>

using namespace ms::model;
using namespace ms::model::theme;

namespace
{
    std::string readTextFile (const std::filesystem::path& path)
    {
        std::ifstream in (path, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    std::filesystem::path midnightMintPath()
    {
        return std::filesystem::path (MS_SOURCE_DIR) / "resources" / "themes" / "examples" / "Midnight-Mint.mrtheme.json";
    }

    ThemeDocument loadMidnightMint()
    {
        const auto text = readTextFile (midnightMintPath());
        const auto parsed = parseThemeJson (text, "Midnight-Mint.mrtheme.json");
        REQUIRE (parsed.errors.empty());
        REQUIRE (parsed.okWithContrast());
        REQUIRE (parsed.theme.has_value());
        return *parsed.theme;
    }

    ThemeDocument makeHighContrastFactoryDoc()
    {
        ThemeDocument doc = loadMidnightMint();
        doc.id = "high-contrast";
        doc.name = "High Contrast";
        doc.description = "Black, white and one yellow signal";
        doc.colours["accent"] = 0xFFFFD400u;
        doc.colours["accentSoft"] = 0x33FFD400u;
        doc.colours["playhead"] = 0xFFFFE14Du;
        return doc;
    }

    ThemeDocument makeAfterglowFactoryDoc()
    {
        ThemeDocument doc = loadMidnightMint();
        doc.id = "afterglow";
        doc.name = "Afterglow";
        doc.description = "Deep ink, soft glowing outlines, one cyan signal";
        doc.dark = true;
        doc.editorialHeadings = false;
        doc.glow = true;
        doc.radius = 12.0;
        doc.radiusSmall = 8.0;
        doc.colours["canvas"] = 0xFF060A14u;
        doc.colours["panel"] = 0xFF0A1020u;
        doc.colours["raised"] = 0xFF0F182Cu;
        doc.colours["control"] = 0xFF14203Au;
        doc.colours["controlHover"] = 0xFF1B2A4Au;
        doc.colours["controlDown"] = 0xFF22345Au;
        doc.colours["hairline"] = 0xFF16223Au;
        doc.colours["line"] = 0xFF22324Fu;
        doc.colours["lineStrong"] = 0xFF2F4468u;
        doc.colours["text"] = 0xFFECF3FFu;
        doc.colours["textDim"] = 0xFFA9B8D4u;
        doc.colours["textFaint"] = 0xFF6F81A3u;
        doc.colours["accent"] = 0xFF3EE0FFu;
        doc.colours["accentSoft"] = 0x2E3EE0FFu;
        doc.colours["onAccent"] = 0xFF041018u;
        doc.colours["playhead"] = 0xFF8BEDFFu;
        doc.colours["record"] = 0xFFFF5470u;
        doc.colours["success"] = 0xFF4FE0A2u;
        doc.colours["warning"] = 0xFFFFD166u;
        doc.colours["danger"] = 0xFFFF6F86u;
        doc.colours["mute"] = 0xFFFFD166u;
        doc.colours["solo"] = 0xFFA98BFFu;
        doc.colours["gridBar"] = 0xFF1A2844u;
        doc.colours["gridBeat"] = 0xFF111B30u;
        doc.colours["gridStep"] = 0xFF0D1526u;
        doc.colours["blackKeyRow"] = 0xFF070C18u;
        doc.colours["whiteKeyRow"] = 0xFF0F182Cu;
        doc.colours["meterLow"] = 0xFF4FE0A2u;
        doc.colours["meterMid"] = 0xFFFFD166u;
        doc.colours["meterHigh"] = 0xFFFF6F86u;
        doc.colours["meterTrack"] = 0xFF040811u;
        doc.colours["onContent"] = 0xFF101216u;
        return doc;
    }

    bool hasErrorOnField (const std::vector<FieldError>& errs, std::string_view substr)
    {
        for (const auto& e : errs)
            if (e.field.find (substr) != std::string::npos)
                return true;
        return false;
    }
}

TEST_CASE ("TM-04: Midnight Mint exact ARGB/RGBA conversion, 39 tokens, and single-look round-trip", "[themeCodec][tm04]")
{
    // Exact file RGBA <-> internal JUCE ARGB conversion contract
    const auto parsedSoft = parseFileHex ("#62E2C333", true);
    REQUIRE (parsedSoft.has_value());
    CHECK (*parsedSoft == 0x3362E2C3u);
    CHECK (formatFileHex (0x3362E2C3u, true) == "#62E2C333");

    // Case-insensitive parse normalizes to uppercase
    const auto lowerSoft = parseFileHex ("#62e2c333", true);
    REQUIRE (lowerSoft.has_value());
    CHECK (*lowerSoft == 0x3362E2C3u);
    const auto lowerRgb = parseFileHex ("#a83814", false);
    REQUIRE (lowerRgb.has_value());
    CHECK (*lowerRgb == 0xFFA83814u);
    CHECK (formatFileHex (*lowerRgb, false) == "#A83814");

    // Non-accentSoft tokens reject 8-digit RGBA when allowAlpha == false
    CHECK_FALSE (parseFileHex ("#62E2C333", false).has_value());
    CHECK_FALSE (parseFileHex ("62E2C3", false).has_value());
    CHECK_FALSE (parseFileHex ("#FFF", false).has_value());
    CHECK_FALSE (parseFileHex ("#GGGGGG", false).has_value());

    // Load checked-in Midnight-Mint.mrtheme.json fixture
    const auto raw = readTextFile (midnightMintPath());
    const auto parsed = parseThemeJson (raw, "Midnight-Mint.mrtheme.json");
    REQUIRE (parsed.ok());
    REQUIRE (parsed.okWithContrast());
    REQUIRE (parsed.theme.has_value());

    const auto& mint = *parsed.theme;
    CHECK (mint.format == kThemeFormat);
    CHECK (mint.schemaVersion == kSchemaVersion);
    CHECK (mint.id == "user.4ec5e2da-9321-4f4f-8279-376dbfb7635d");
    CHECK (isUserThemeId (mint.id));
    CHECK (mint.revision == 1);
    CHECK (mint.name == "Midnight Mint");
    CHECK (mint.description == "High Contrast with a mint signal and cool playhead");
    CHECK (mint.dark == true);
    CHECK (mint.editorialHeadings == false);
    CHECK (mint.glow == false);
    CHECK_THAT (mint.radius, Catch::Matchers::WithinAbs (8.0, 1e-9));
    CHECK_THAT (mint.radiusSmall, Catch::Matchers::WithinAbs (5.0, 1e-9));
    REQUIRE (mint.colours.size() == kTokenCount);
    CHECK (mint.colours.at ("canvas") == 0xFF000000u);
    CHECK (mint.colours.at ("accent") == 0xFF62E2C3u);
    CHECK (mint.colours.at ("accentSoft") == 0x3362E2C3u);
    CHECK (mint.colours.at ("onAccent") == 0xFF000000u);
    CHECK (mint.colours.at ("playhead") == 0xFFB7F6E6u);
    CHECK (mint.colours.at ("onContent") == 0xFF101216u);

    // Serialize and re-parse -> exact token, alpha, style, radius, and metadata parity
    ThemeDocument withMeta = mint;
    withMeta.creator = "Studio Test";
    withMeta.tags = { "high-contrast", "mint", "dark" };
    const auto serialized = serializeThemeJson (withMeta);
    CHECK (serialized.find ("\"accentSoft\": \"#62E2C333\"") != std::string::npos);
    CHECK (serialized.find ("\"accent\": \"#62E2C3\"") != std::string::npos);

    const auto roundTripped = parseThemeJson (serialized, "roundtrip.mrtheme.json");
    REQUIRE (roundTripped.okWithContrast());
    REQUIRE (roundTripped.theme.has_value());
    CHECK (canonicalContentEqual (withMeta, *roundTripped.theme));
    CHECK (contentFingerprint (withMeta) == contentFingerprint (*roundTripped.theme));
    CHECK (roundTripped.theme->id == withMeta.id);
    CHECK (roundTripped.theme->revision == withMeta.revision);
    CHECK (roundTripped.theme->colours == withMeta.colours);
    CHECK (roundTripped.theme->colours.at ("accentSoft") == 0x3362E2C3u);

    // Canonical fingerprint ignores ID, revision, key order, and whitespace
    ThemeDocument reId = withMeta;
    reId.id = generateUserThemeId();
    reId.revision = 9;
    CHECK (reId.id != withMeta.id);
    CHECK (isUserThemeId (reId.id));
    CHECK (canonicalContentEqual (withMeta, reId));
    CHECK (contentFingerprint (withMeta) == contentFingerprint (reId));
}

TEST_CASE ("TM-04: Identity helpers, fresh user UUIDs, pack round-trip, and legacy reference adapter", "[themeCodec][tm04]")
{
    // All 14 reserved factory IDs are recognized and distinct from user.<uuid>
    REQUIRE (reservedFactoryIds().size() == 14u);
    for (const char* fid : reservedFactoryIds())
    {
        CHECK (isReservedFactoryId (fid));
        CHECK_FALSE (isUserThemeId (fid));
        CHECK (isValidThemeId (fid));
        const auto copyId = deterministicFactoryCopyId (fid);
        CHECK (isUserThemeId (copyId));
        CHECK_FALSE (isReservedFactoryId (copyId));
        CHECK (copyId == deterministicFactoryCopyId (fid));
    }
    CHECK (deterministicFactoryCopyId ("studio-night") != deterministicFactoryCopyId ("high-contrast"));

    // Fresh user UUID generation produces unique lowercase RFC 4122 user.<uuid> IDs
    std::set<std::string> generated;
    for (int i = 0; i < 32; ++i)
    {
        const auto id = generateUserThemeId();
        CHECK (isUserThemeId (id));
        CHECK (generated.insert (id).second);
    }

    // Pack .mrthemes.json round-trip
    ThemeDocument a = loadMidnightMint();
    ThemeDocument b = makeAfterglowFactoryDoc();
    b.id = generateUserThemeId();
    b.name = "Afterglow Portable Copy";
    b.revision = 2;

    ThemePackDocument pack;
    pack.name = "Studio Night Pack";
    pack.description = "Two dark themes for testing";
    pack.creator = "QA Bot";
    pack.themes = { a, b };

    const auto packJson = serializeThemePackJson (pack);
    const auto parsedPack = parseThemePackJson (packJson, "test.mrthemes.json");
    REQUIRE (parsedPack.ok());
    REQUIRE (parsedPack.pack.has_value());
    REQUIRE (parsedPack.entries.size() == 2u);
    CHECK (parsedPack.pack->name == "Studio Night Pack");
    CHECK (parsedPack.pack->creator == "QA Bot");
    REQUIRE (parsedPack.pack->themes.size() == 2u);
    CHECK (canonicalContentEqual (a, parsedPack.pack->themes[0]));
    CHECK (canonicalContentEqual (b, parsedPack.pack->themes[1]));
    CHECK (parsedPack.pack->themes[0].colours.at ("accentSoft") == 0x3362E2C3u);
    CHECK (parsedPack.pack->themes[1].glow == true);

    // Legacy "Mr Music Studio built-in Looks reference" adapter restores afterglow glow=true
    const auto afterglowFactory = makeAfterglowFactoryDoc();
    const auto hcFactory = makeHighContrastFactoryDoc();
    const std::vector<ThemeDocument> factories { afterglowFactory, hcFactory };

    auto coloursToLegacyJson = [] (const std::map<std::string, palette::Argb>& cols)
    {
        std::string s = "{";
        bool first = true;
        for (const char* tok : canonicalTokenNames())
        {
            if (! first) s += ",";
            first = false;
            const auto v = cols.at (tok);
            const bool alpha = (std::string_view (tok) == "accentSoft") && (((v >> 24) & 0xFFu) != 0xFFu);
            s += "\"" + std::string (tok) + "\":\"" + formatFileHex (v, alpha) + "\"";
        }
        s += "}";
        return s;
    };

    // Note: legacy export intentionally omits "glow" and includes ignored "makeYourOwn" / "sourceUrl"
    const std::string legacyJson =
        "{"
        "\"format\":\"Mr Music Studio built-in Looks reference\","
        "\"sourceUrl\":\"https://example.invalid/should-not-follow\","
        "\"looks\":["
        "  {\"id\":\"afterglow\",\"name\":\"Afterglow\",\"mood\":\"Deep ink, soft glowing outlines, one cyan signal\","
        "   \"dark\":true,\"editorialHeadings\":false,\"radius\":12,\"radiusSmall\":8,"
        "   \"makeYourOwn\":\"#000000 #FFFFFF\","
        "   \"colours\":" + coloursToLegacyJson (afterglowFactory.colours) + "},"
        "  {\"id\":\"high-contrast\",\"name\":\"High Contrast\",\"description\":\"Modified accent\","
        "   \"dark\":true,\"editorialHeadings\":false,\"radius\":8,\"radiusSmall\":5,"
        "   \"colours\":" + coloursToLegacyJson (a.colours) + "}"
        "]}";

    const auto legacyRes = parseLegacyReferenceJson (legacyJson, factories, "Mr-Music-Studio-Built-In-Looks.json");
    REQUIRE (legacyRes.ok());
    REQUIRE (legacyRes.entries.size() == 2u);

    // Afterglow: glow restored to true, matched factory ID, identical to factory
    CHECK (legacyRes.entries[0].originalId == "afterglow");
    CHECK (legacyRes.entries[0].theme.glow == true);
    CHECK (legacyRes.entries[0].glowRestored == true);
    CHECK (legacyRes.entries[0].matchedFactoryId == true);
    CHECK (legacyRes.entries[0].identicalToFactory == true);
    CHECK (legacyRes.entries[0].contrast.passes());

    // High Contrast with mint colours: matched factory ID, NOT identical to factory, glow stays false
    CHECK (legacyRes.entries[1].originalId == "high-contrast");
    CHECK (legacyRes.entries[1].theme.glow == false);
    CHECK (legacyRes.entries[1].matchedFactoryId == true);
    CHECK (legacyRes.entries[1].identicalToFactory == false);

    // Unrecognized root format rejected cleanly with guidance
    const auto badLegacy = parseLegacyReferenceJson (R"({"format":"something-else","looks":[]})", factories, "unknown.json");
    CHECK_FALSE (badLegacy.ok());
    CHECK (hasErrorOnField (badLegacy.errors, "format"));
}

TEST_CASE ("TM-05: Strict safety limits, UTF-8, duplicate keys, nesting, types, alpha, path traversal, and schemaVersion", "[themeCodec][tm05]")
{
    const auto validJson = serializeThemeJson (loadMidnightMint());

    SECTION ("Malformed UTF-8 rejected with field error")
    {
        std::string badUtf8 = validJson;
        badUtf8.replace (badUtf8.find ("Midnight Mint"), 4, "\xC0\xAF\xFF\xFE");
        const auto r = parseThemeJson (badUtf8, "bad-utf8.mrtheme.json");
        CHECK_FALSE (r.ok());
        REQUIRE_FALSE (r.errors.empty());
        CHECK (r.errors[0].file == "bad-utf8.mrtheme.json");
        CHECK_FALSE (r.errors[0].field.empty());
    }

    SECTION ("Duplicate JSON keys rejected at root and inside colours")
    {
        const std::string dupRoot = R"({"format":"mr-music-studio.theme","format":"mr-music-studio.theme"})";
        const auto r1 = parseThemeJson (dupRoot, "dup-root.mrtheme.json");
        CHECK_FALSE (r1.ok());
        CHECK (hasErrorOnField (r1.errors, "format"));

        std::string dupCol = validJson;
        const auto pos = dupCol.find ("\"canvas\":");
        REQUIRE (pos != std::string::npos);
        dupCol.insert (pos, "\"canvas\": \"#000000\",\n    ");
        const auto r2 = parseThemeJson (dupCol, "dup-col.mrtheme.json");
        CHECK_FALSE (r2.ok());
        CHECK (hasErrorOnField (r2.errors, "colours.canvas"));
    }

    SECTION ("Oversized look (>128 KiB), oversized pack (>8 MiB), and >100 pack entries rejected before work")
    {
        const std::string hugeLook (kMaxLookBytes + 64u, ' ');
        const auto rLook = parseThemeJson (hugeLook, "huge.mrtheme.json");
        CHECK_FALSE (rLook.ok());
        REQUIRE_FALSE (rLook.errors.empty());
        CHECK (rLook.errors[0].file == "huge.mrtheme.json");

        const std::string hugePack (kMaxPackBytes + 64u, ' ');
        const auto rPackBytes = parseThemePackJson (hugePack, "huge.mrthemes.json");
        CHECK_FALSE (rPackBytes.ok());
        REQUIRE_FALSE (rPackBytes.errors.empty());

        std::string pack101 = R"({"format":"mr-music-studio.theme-pack","schemaVersion":1,"themes":[)";
        for (int i = 0; i < 101; ++i)
        {
            if (i > 0) pack101 += ",";
            pack101 += "{}";
        }
        pack101 += "]}";
        const auto rPackCount = parseThemePackJson (pack101, "101.mrthemes.json");
        CHECK_FALSE (rPackCount.ok());
        CHECK (hasErrorOnField (rPackCount.errors, "themes"));
    }

    SECTION ("JSON nesting depth > 12 rejected")
    {
        std::string deep;
        for (int i = 0; i < 14; ++i) deep += "{\"a\":";
        deep += "1";
        for (int i = 0; i < 14; ++i) deep += "}";
        const auto r = parseThemeJson (deep, "deep.mrtheme.json");
        CHECK_FALSE (r.ok());
        REQUIRE_FALSE (r.errors.empty());
    }

    SECTION ("Trailing content after root object rejected")
    {
        const auto r = parseThemeJson (validJson + " {\"extra\":true}", "trailing.mrtheme.json");
        CHECK_FALSE (r.ok());
        REQUIRE_FALSE (r.errors.empty());
    }

    SECTION ("Non-finite numbers, invalid literals, and bad radius ranges rejected")
    {
        auto replaceRadius = [&] (std::string replacement)
        {
            std::string s = validJson;
            const auto pos = s.find ("\"radius\": 8");
            REQUIRE (pos != std::string::npos);
            s.replace (pos, std::string ("\"radius\": 8").size(), "\"radius\": " + replacement);
            return s;
        };

        CHECK_FALSE (parseThemeJson (replaceRadius ("1e500"), "inf.mrtheme.json").ok());
        CHECK_FALSE (parseThemeJson (replaceRadius ("NaN"), "nan.mrtheme.json").ok());
        CHECK_FALSE (parseThemeJson (replaceRadius ("Infinity"), "infinity.mrtheme.json").ok());
        CHECK_FALSE (parseThemeJson (replaceRadius ("-1"), "neg.mrtheme.json").ok());
        CHECK_FALSE (parseThemeJson (replaceRadius ("25"), "over.mrtheme.json").ok());
        CHECK_FALSE (parseThemeJson (replaceRadius ("08"), "leadzero.mrtheme.json").ok());

        // radiusSmall > radius
        std::string badSmall = validJson;
        badSmall.replace (badSmall.find ("\"radiusSmall\": 5"), std::string ("\"radiusSmall\": 5").size(), "\"radiusSmall\": 12");
        const auto rSmall = parseThemeJson (badSmall, "small-gt-radius.mrtheme.json");
        CHECK_FALSE (rSmall.ok());
        CHECK (hasErrorOnField (rSmall.errors, "radiusSmall"));

        // Direct validateDocument rejects NaN/Inf
        ThemeDocument badDoc = loadMidnightMint();
        badDoc.radius = std::numeric_limits<double>::quiet_NaN();
        CHECK (hasErrorOnField (validateDocument (badDoc, "mem"), "radius"));
    }

    SECTION ("Missing tokens, unknown tokens, unknown root fields, and non-opaque non-accentSoft alpha rejected")
    {
        // Missing token
        std::string missingTok = validJson;
        const auto p = missingTok.find ("    \"band7\": \"#FF8A9E\"\n");
        REQUIRE (p != std::string::npos);
        // Also remove trailing comma on band6
        const auto b6 = missingTok.find ("\"band6\": \"#F2C14E\",");
        REQUIRE (b6 != std::string::npos);
        missingTok.replace (b6, std::string ("\"band6\": \"#F2C14E\",").size(), "\"band6\": \"#F2C14E\"");
        missingTok.erase (missingTok.find ("    \"band7\": \"#FF8A9E\"\n"), std::string ("    \"band7\": \"#FF8A9E\"\n").size());
        const auto rMissing = parseThemeJson (missingTok, "missing-band7.mrtheme.json");
        CHECK_FALSE (rMissing.ok());
        CHECK (hasErrorOnField (rMissing.errors, "colours.band7"));

        // Unknown colour token
        std::string unknownTok = validJson;
        unknownTok.insert (unknownTok.find ("\"canvas\":"), "\"customGlow\": \"#112233\",\n    ");
        const auto rUnknown = parseThemeJson (unknownTok, "unknown-tok.mrtheme.json");
        CHECK_FALSE (rUnknown.ok());
        CHECK (hasErrorOnField (rUnknown.errors, "colours.customGlow"));

        // Unknown root field (e.g. script/font injection attempt)
        std::string scriptField = validJson;
        scriptField.insert (scriptField.find ("\"dark\":"), "\"script\": \"alert(1)\",\n  ");
        const auto rScript = parseThemeJson (scriptField, "script.mrtheme.json");
        CHECK_FALSE (rScript.ok());
        CHECK (hasErrorOnField (rScript.errors, "script"));

        // Non-opaque alpha on non-accentSoft token (canvas, text, accent)
        std::string alphaCanvas = validJson;
        alphaCanvas.replace (alphaCanvas.find ("\"canvas\": \"#000000\""), std::string ("\"canvas\": \"#000000\"").size(), "\"canvas\": \"#00000080\"");
        const auto rAlpha = parseThemeJson (alphaCanvas, "alpha-canvas.mrtheme.json");
        CHECK_FALSE (rAlpha.ok());
        CHECK (hasErrorOnField (rAlpha.errors, "colours.canvas"));
    }

    SECTION ("Path traversal, control chars, invalid IDs, and unsupported schemaVersion rejected")
    {
        CHECK (isDangerousPath ("../escape"));
        CHECK (isDangerousPath ("..\\escape"));
        CHECK (isDangerousPath ("a/b"));
        CHECK (isDangerousPath ("C:foo"));
        CHECK (isDangerousPath (std::string ("bad\x01id", 6)));
        CHECK_FALSE (isDangerousPath ("user.4ec5e2da-9321-4f4f-8279-376dbfb7635d"));

        std::string traversal = validJson;
        traversal.replace (traversal.find ("user.4ec5e2da-9321-4f4f-8279-376dbfb7635d"), 41, "../evil");
        const auto rTrav = parseThemeJson (traversal, "trav.mrtheme.json");
        CHECK_FALSE (rTrav.ok());
        CHECK (hasErrorOnField (rTrav.errors, "id"));

        // Control char via \u0007 in name
        std::string ctrlName = validJson;
        ctrlName.replace (ctrlName.find ("Midnight Mint"), 13, "Midnight\\u0007Mint");
        const auto rCtrl = parseThemeJson (ctrlName, "ctrl.mrtheme.json");
        CHECK_FALSE (rCtrl.ok());
        CHECK (hasErrorOnField (rCtrl.errors, "name"));

        // Unsupported schemaVersion
        std::string v2 = validJson;
        v2.replace (v2.find ("\"schemaVersion\": 1"), std::string ("\"schemaVersion\": 1").size(), "\"schemaVersion\": 2");
        const auto rV2 = parseThemeJson (v2, "v2.mrtheme.json");
        CHECK_FALSE (rV2.ok());
        CHECK (rV2.unsupportedVersion == true);
        CHECK (hasErrorOnField (rV2.errors, "schemaVersion"));

        // Duplicate ID inside a pack
        ThemeDocument a = loadMidnightMint();
        ThemePackDocument dupPack;
        dupPack.name = "Dup Pack";
        dupPack.themes = { a, a };
        const auto rDupPack = parseThemePackJson (serializeThemePackJson (dupPack), "dup.mrthemes.json");
        CHECK_FALSE (rDupPack.ok());
        REQUIRE (rDupPack.entries.size() == 2u);
        CHECK (rDupPack.entries[0].ok());
        CHECK (rDupPack.entries[1].duplicateId == true);
        CHECK_FALSE (rDupPack.entries[1].ok());
        CHECK (hasErrorOnField (rDupPack.errors, "themes[1].id"));
    }
}

TEST_CASE ("TM-08: Contrast validation parity (17 + 7 chord degrees + alpha compositing) and non-mutating repair preview", "[themeCodec][tm08]")
{
    const auto mint = loadMidnightMint();
    const auto report = validateContrast (mint.colours);
    const auto base17 = palette::checkAll (mint.colours);

    // Exact 17 palette::checkAll pairs + 7 independent onContent vs chord degrees = 24 mandatory checks
    REQUIRE (base17.size() == 17u);
    REQUIRE (report.requiredChecks.size() == 24u);
    REQUIRE (report.advisoryChecks.size() == 1u);
    CHECK (report.advisoryChecks[0].fg == "lineStrong");
    CHECK (report.advisoryChecks[0].bg == "panel");
    CHECK (report.passes());
    CHECK (report.failureCount() == 0);

    for (std::size_t i = 0; i < 17u; ++i)
    {
        CHECK (report.requiredChecks[i].fg == base17[i].fg);
        CHECK (report.requiredChecks[i].bg == base17[i].bg);
        CHECK_THAT (report.requiredChecks[i].ratio, Catch::Matchers::WithinAbs (base17[i].ratio, 1e-9));
        CHECK_THAT (report.requiredChecks[i].minimum, Catch::Matchers::WithinAbs (base17[i].minimum, 1e-9));
    }

    for (int d = 0; d < 7; ++d)
    {
        const auto& chk = report.requiredChecks[17u + static_cast<std::size_t> (d)];
        CHECK (chk.fg == "onContent");
        CHECK_THAT (chk.minimum, Catch::Matchers::WithinAbs (4.5, 1e-9));
        const double expected = palette::contrast (mint.colours.at ("onContent"), harmony::degreeColour (d));
        CHECK_THAT (chk.ratio, Catch::Matchers::WithinAbs (expected, 1e-9));
        CHECK (chk.passes());
    }

    // Advisory lineStrong below 1.5 does NOT fail mandatory report.passes()
    ThemeDocument lowOutline = mint;
    lowOutline.colours["lineStrong"] = lowOutline.colours["panel"];
    const auto advRep = validateContrast (lowOutline.colours);
    CHECK (advRep.passes());
    CHECK_FALSE (advRep.advisoryChecks[0].passes());

    // Alpha compositing over background: translucent white (0x40FFFFFF) over black (0xFF000000) blends to ~#404040
    const double alphaRatio = palette::contrast (0x40FFFFFFu, 0xFF000000u);
    const double opaqueRatio = palette::contrast (0xFFFFFFFFu, 0xFF000000u);
    CHECK (alphaRatio < 4.5);
    CHECK (alphaRatio < opaqueRatio);
    CHECK_THAT (alphaRatio, Catch::Matchers::WithinAbs (palette::contrast (0xFF404040u, 0xFF000000u), 0.05));

    // Failing theme: unreadable text, unreadable accent, bad band1, and white onContent failing chord degrees
    ThemeDocument broken = mint;
    broken.colours["text"] = 0xFF101010u;       // near-black on black canvas/panel
    broken.colours["textDim"] = 0xFF121212u;
    broken.colours["textFaint"] = 0xFF121212u;
    broken.colours["accent"] = 0xFF121212u;
    broken.colours["onAccent"] = 0xFF121212u;
    broken.colours["band1"] = 0xFF101010u;
    broken.colours["onContent"] = 0xFFFFFFFFu;  // fails against bright chord degree colours

    const auto brokenSnapshot = broken;
    const auto brokenReport = validateContrast (broken.colours);
    CHECK_FALSE (brokenReport.passes());
    CHECK (brokenReport.failureCount() >= 10);

    // Explicit repair preview operates on a copy and NEVER silently mutates the original
    const auto repair = buildRepairPreview (broken);
    CHECK (broken.colours == brokenSnapshot.colours);
    CHECK (repair.report.passes());
    CHECK (repair.report.failureCount() == 0);
    CHECK_FALSE (repair.changes.empty());
    CHECK (validateContrast (repair.repaired.colours).passes());
}

TEST_CASE ("TM-14: current-look.json snapshot envelope codec and privacy hygiene", "[themeCodec][tm14]")
{
    const auto mint = loadMidnightMint();

    CurrentLookSnapshot snap;
    snap.generation = 7;
    snap.theme = mint;

    const auto json = serializeSnapshotJson (snap);
    CHECK (json.find ("\"format\": \"mr-music-studio.current-look\"") != std::string::npos);
    CHECK (json.find ("\"schemaVersion\": 1") != std::string::npos);
    CHECK (json.find ("\"generation\": 7") != std::string::npos);
    CHECK (json.find ("\"accentSoft\": \"#62E2C333\"") != std::string::npos);
    // Zero private metadata, local paths, or host settings
    CHECK (json.find ("app.settings") == std::string::npos);
    CHECK (json.find ("Users") == std::string::npos);
    CHECK (json.find ("AppData") == std::string::npos);
    CHECK (json.find ("password") == std::string::npos);

    const auto parsed = parseSnapshotJson (json, "current-look.json");
    REQUIRE (parsed.ok());
    REQUIRE (parsed.snapshot.has_value());
    CHECK (parsed.snapshot->format == kSnapshotFormat);
    CHECK (parsed.snapshot->schemaVersion == kSchemaVersion);
    CHECK (parsed.snapshot->generation == 7);
    CHECK (canonicalContentEqual (mint, parsed.snapshot->theme));
    CHECK (parsed.snapshot->theme.colours.at ("accentSoft") == 0x3362E2C3u);

    // Reject extra private metadata fields in envelope
    std::string leaky = json;
    leaky.insert (leaky.find ("\"generation\":"), "\"settingsPath\": \"C:/Users/secret/app.settings\",\n  ");
    const auto rLeaky = parseSnapshotJson (leaky, "current-look.json");
    CHECK_FALSE (rLeaky.ok());
    CHECK (hasErrorOnField (rLeaky.errors, "settingsPath"));

    // Reject non-positive generation
    std::string zeroGen = json;
    zeroGen.replace (zeroGen.find ("\"generation\": 7"), std::string ("\"generation\": 7").size(), "\"generation\": 0");
    const auto rZeroGen = parseSnapshotJson (zeroGen, "current-look.json");
    CHECK_FALSE (rZeroGen.ok());
    CHECK (hasErrorOnField (rZeroGen.errors, "generation"));

    // Reject unsupported schemaVersion
    std::string v9 = json;
    v9.replace (v9.find ("\"schemaVersion\": 1"), std::string ("\"schemaVersion\": 1").size(), "\"schemaVersion\": 9");
    const auto rV9 = parseSnapshotJson (v9, "current-look.json");
    CHECK_FALSE (rV9.ok());
    CHECK (rV9.unsupportedVersion == true);

    // Reject snapshot whose theme fails mandatory contrast
    CurrentLookSnapshot badContrastSnap = snap;
    badContrastSnap.theme.colours["text"] = 0xFF000000u;
    const auto rBadContrast = parseSnapshotJson (serializeSnapshotJson (badContrastSnap), "current-look.json");
    CHECK_FALSE (rBadContrast.ok());
    CHECK_FALSE (rBadContrast.contrast.passes());
}
