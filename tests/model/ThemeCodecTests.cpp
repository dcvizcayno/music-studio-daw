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

TEST_CASE ("TM-04 Legacy 390: All 10 original built-in Looks (390 exact tokens), Afterglow glow restoration, and zero factory overwrites",
           "[themeCodec][tm04][legacy390]")
{
    struct LegacyLookSpec
    {
        const char* id;
        const char* name;
        const char* mood;
        bool dark;
        bool editorialHeadings;
        bool expectedGlow;
        double radius;
        double radiusSmall;
        std::array<const char*, kTokenCount> fileHex;
    };

    // Exact 10 original built-in Looks x 39 canonical tokens = 390 colour tokens
    // in canonicalTokenNames() order (file hex RGBA for accentSoft, RGB for all other 38 tokens).
    static const std::array<LegacyLookSpec, 10> kOriginalLooks { {
        {
            "studio-night", "Studio Night", "Layered graphite, one violet signal",
            true, false, false, 6.0, 4.0,
            { {
                "#0C0E12", "#12151A", "#181C22", "#20252D", "#29303A", "#313946",
                "#232830", "#2D333D", "#3B4350",
                "#E8EAF0", "#A0A8B6", "#667080",
                "#8B7CFF", "#8B7CFF33", "#0C0E12", "#B7ADFF", "#FF4D5E",
                "#3DDC97", "#F5B440", "#FF5A5F", "#F5B440", "#4FC3F7",
                "#2B313B", "#1D2128", "#161A20", "#0D1014", "#171B22",
                "#3DDC97", "#E4D54A", "#FF5A5F", "#0A0C0F",
                "#101216",
                "#7D6BFF", "#A98BFF", "#4F9DFF", "#36CBE6", "#4FD9A0", "#F2C14E", "#FF8A9E"
            } }
        },
        {
            "paper-atelier", "Paper Atelier", "Warm paper, ink and a single ember",
            false, true, false, 10.0, 6.0,
            { {
                "#F1ECE3", "#F8F5EF", "#FFFDF9", "#EDE7DC", "#E5DED1", "#DBD3C4",
                "#E3DCCF", "#D6CEBF", "#BFB5A3",
                "#1E1A15", "#5E554A", "#766C5C",
                "#C4471F", "#C4471F29", "#FFFFFF", "#C4471F", "#D62F3C",
                "#2E9E6A", "#B7790B", "#CF3434", "#B7790B", "#2D7FB0",
                "#D4CBBB", "#E4DDD0", "#ECE6DB", "#E8E1D5", "#F6F2EB",
                "#2E9E6A", "#D3A92A", "#D23C3C", "#E2DACC",
                "#101216",
                "#5A49D6", "#8565D6", "#2F6FD0", "#13889E", "#1F8A5F", "#A8720C", "#C2405A"
            } }
        },
        {
            "moss-signal", "Moss & Signal", "Deep moss with a lime signal",
            true, true, false, 10.0, 6.0,
            { {
                "#0B1510", "#0F1C15", "#14241B", "#1B2E23", "#22392B", "#2A4535",
                "#1C2D23", "#26392E", "#34503F",
                "#E9F2EA", "#A3B8A8", "#7B9483",
                "#C5F03A", "#C5F03A2E", "#0B1510", "#D8F77A", "#FF5D5D",
                "#5FE39A", "#F2C14E", "#FF6464", "#F2C14E", "#6FD3FF",
                "#22362A", "#172820", "#12211A", "#0A140F", "#132219",
                "#5FE39A", "#E4D54A", "#FF6464", "#07100B",
                "#101216",
                "#7D6BFF", "#A98BFF", "#4F9DFF", "#36CBE6", "#4FD9A0", "#F2C14E", "#FF8A9E"
            } }
        },
        {
            "gallery", "Gallery", "White walls, black type, one cobalt accent",
            false, true, false, 12.0, 8.0,
            { {
                "#F3F3F1", "#FFFFFF", "#FFFFFF", "#F0F0ED", "#E7E7E3", "#DCDCD7",
                "#E6E6E2", "#D9D9D4", "#BDBDB7",
                "#111111", "#55554F", "#6E6E68",
                "#2B59FF", "#2B59FF26", "#FFFFFF", "#2B59FF", "#E5383B",
                "#1F9D61", "#B5780A", "#D93636", "#B5780A", "#1E78C8",
                "#D9D9D4", "#E9E9E5", "#F1F1EE", "#ECECE8", "#FAFAF8",
                "#1F9D61", "#D3A92A", "#D93636", "#E4E4E0",
                "#101216",
                "#5A49D6", "#8565D6", "#2F6FD0", "#13889E", "#1F8A5F", "#A8720C", "#C2405A"
            } }
        },
        {
            "afterglow", "Afterglow", "Deep ink, soft glowing outlines, one cyan signal",
            true, false, true, 12.0, 8.0,
            { {
                "#060A14", "#0A1020", "#0F182C", "#14203A", "#1B2A4A", "#22345A",
                "#16223A", "#22324F", "#2F4468",
                "#ECF3FF", "#A9B8D4", "#6F81A3",
                "#3EE0FF", "#3EE0FF2E", "#041018", "#8BEDFF", "#FF5470",
                "#4FE0A2", "#FFD166", "#FF6F86", "#FFD166", "#A98BFF",
                "#1A2844", "#111B30", "#0D1526", "#070C18", "#0F182C",
                "#4FE0A2", "#FFD166", "#FF6F86", "#040811",
                "#101216",
                "#7D6BFF", "#A98BFF", "#4F9DFF", "#36CBE6", "#4FD9A0", "#F2C14E", "#FF8A9E"
            } }
        },
        {
            "dusk-rose", "Dusk Rose", "Plum dusk with a rose signal",
            true, false, false, 8.0, 5.0,
            { {
                "#16101A", "#1E1622", "#261E2A", "#2E2631", "#38313B", "#433C46",
                "#2E2631", "#39323D", "#4B454E",
                "#F3E9F0", "#A89FA8", "#7E757F",
                "#FF8FB1", "#FF8FB133", "#000000", "#FFB1C8", "#FF4D5E",
                "#3DDC97", "#F5B440", "#FF5A5F", "#F5B440", "#4FC3F7",
                "#352D38", "#29222D", "#241C28", "#130E16", "#261E2A",
                "#3DDC97", "#E4D54A", "#FF5A5F", "#0F0B12",
                "#101216",
                "#7D6BFF", "#A98BFF", "#4F9DFF", "#36CBE6", "#4FD9A0", "#F2C14E", "#FF8A9E"
            } }
        },
        {
            "sea-glass", "Sea Glass", "Deep teal water, one sea-glass green",
            true, false, false, 8.0, 5.0,
            { {
                "#0B1517", "#11201F", "#192827", "#22302F", "#2D3A39", "#384544",
                "#22302F", "#2E3B3A", "#414D4C",
                "#E4F2EF", "#9AA9A6", "#707E7D",
                "#5FE3C0", "#5FE3C033", "#000000", "#8FEBD3", "#FF4D5E",
                "#3DDC97", "#F5B440", "#FF5A5F", "#F5B440", "#4FC3F7",
                "#293635", "#1D2B2A", "#172625", "#091214", "#192827",
                "#3DDC97", "#E4D54A", "#FF5A5F", "#080F10",
                "#101216",
                "#7D6BFF", "#A98BFF", "#4F9DFF", "#36CBE6", "#4FD9A0", "#F2C14E", "#FF8A9E"
            } }
        },
        {
            "ember", "Ember", "Charcoal and a warm ember orange",
            true, false, false, 8.0, 5.0,
            { {
                "#140D0A", "#1D1410", "#251C18", "#2D2421", "#382F2C", "#423A37",
                "#2D2421", "#38302D", "#4A4340",
                "#F6EBE2", "#AAA099", "#7F756E",
                "#FF9A4D", "#FF9A4D33", "#000000", "#FFB882", "#FF4D5E",
                "#3DDC97", "#F5B440", "#FF5A5F", "#F5B440", "#4FC3F7",
                "#342C28", "#28201C", "#231A16", "#110B09", "#251C18",
                "#3DDC97", "#E4D54A", "#FF5A5F", "#0E0907",
                "#101216",
                "#7D6BFF", "#A98BFF", "#4F9DFF", "#36CBE6", "#4FD9A0", "#F2C14E", "#FF8A9E"
            } }
        },
        {
            "linen", "Linen", "Natural linen with a forest green signal",
            false, false, false, 8.0, 5.0,
            { {
                "#F4F1EA", "#FBF9F4", "#FDFDFB", "#EEEDE8", "#E4E4DF", "#DBDAD5",
                "#E7E5E0", "#DAD9D4", "#BFBDB9",
                "#1B1D1A", "#696A66", "#8F8F8B",
                "#2F6F4F", "#2F6F4F29", "#FFFFFF", "#2F6F4F", "#D62F3C",
                "#2E9E6A", "#B7790B", "#CF3434", "#B7790B", "#2D7FB0",
                "#D8D6D2", "#E9E8E3", "#F2F0EB", "#EEEDE8", "#FDFBF8",
                "#2E9E6A", "#D3A92A", "#D23C3C", "#E2E0DC",
                "#101216",
                "#5A49D6", "#8565D6", "#2F6FD0", "#13889E", "#1F8A5F", "#A8720C", "#C2405A"
            } }
        },
        {
            "high-contrast", "High Contrast", "Black, white and one yellow signal",
            true, false, false, 8.0, 5.0,
            { {
                "#000000", "#0A0A0A", "#131313", "#1B1B1B", "#2A2A2A", "#383838",
                "#3A3A3A", "#555555", "#8A8A8A",
                "#FFFFFF", "#D6D6D6", "#A8A8A8",
                "#FFD400", "#FFD40033", "#000000", "#FFE14D", "#FF4D5E",
                "#3DDC97", "#F5B440", "#FF5A5F", "#F5B440", "#4FC3F7",
                "#3A3A3A", "#262626", "#181818", "#000000", "#131313",
                "#3DDC97", "#E4D54A", "#FF5A5F", "#000000",
                "#101216",
                "#7D6BFF", "#A98BFF", "#4F9DFF", "#36CBE6", "#4FD9A0", "#F2C14E", "#FF8A9E"
            } }
        }
    } };

    const auto& tokenNames = canonicalTokenNames();

    // Build registered factory ThemeDocuments + legacy JSON payload (deliberately omitting "glow").
    std::vector<ThemeDocument> factories;
    factories.reserve (kOriginalLooks.size());

    std::ostringstream json;
    json << "{\"format\":\"Mr Music Studio built-in Looks reference\","
         << "\"sourceUrl\":\"https://example.invalid/ignored\","
         << "\"looks\":[";

    for (std::size_t i = 0; i < kOriginalLooks.size(); ++i)
    {
        const auto& spec = kOriginalLooks[i];
        ThemeDocument fdoc;
        fdoc.id = spec.id;
        fdoc.name = spec.name;
        fdoc.description = spec.mood;
        fdoc.dark = spec.dark;
        fdoc.editorialHeadings = spec.editorialHeadings;
        fdoc.glow = spec.expectedGlow;
        fdoc.radius = spec.radius;
        fdoc.radiusSmall = spec.radiusSmall;

        if (i > 0)
            json << ",";
        json << "{\"id\":\"" << spec.id << "\","
             << "\"name\":\"" << spec.name << "\","
             << "\"mood\":\"" << spec.mood << "\","
             << "\"dark\":" << (spec.dark ? "true" : "false") << ","
             << "\"editorialHeadings\":" << (spec.editorialHeadings ? "true" : "false") << ","
             << "\"radius\":" << static_cast<int> (spec.radius) << ","
             << "\"radiusSmall\":" << static_cast<int> (spec.radiusSmall) << ","
             << "\"makeYourOwn\":\"" << spec.fileHex[0] << " " << spec.fileHex[12] << "\","
             << "\"colours\":{";

        for (std::size_t t = 0; t < kTokenCount; ++t)
        {
            const bool allowAlpha = (std::string_view (tokenNames[t]) == "accentSoft");
            const auto parsedHex = parseFileHex (spec.fileHex[t], allowAlpha);
            REQUIRE (parsedHex.has_value());
            fdoc.colours[tokenNames[t]] = *parsedHex;

            if (t > 0)
                json << ",";
            json << "\"" << tokenNames[t] << "\":\"" << spec.fileHex[t] << "\"";
        }
        json << "}}";
        factories.push_back (std::move (fdoc));
    }
    json << "]}";

    const std::string legacyPayload = json.str();

    // 1. Parse against registered factories: exact 390-token parity, glow restoration, zero overwrites
    const auto res = parseLegacyReferenceJson (legacyPayload, factories, "Mr-Music-Studio-Built-In-Looks.json");
    REQUIRE (res.ok());
    REQUIRE (res.errors.empty());
    REQUIRE (res.entries.size() == 10u);

    std::size_t totalTokensVerified = 0;
    for (std::size_t i = 0; i < kOriginalLooks.size(); ++i)
    {
        const auto& spec = kOriginalLooks[i];
        const auto& entry = res.entries[i];
        INFO ("Legacy look: " << spec.id);

        CHECK (entry.originalId == spec.id);
        CHECK (isReservedFactoryId (entry.originalId));
        CHECK (entry.matchedFactoryId == true);
        CHECK (entry.identicalToFactory == true);
        CHECK (entry.theme.name == spec.name);
        CHECK (entry.theme.description == spec.mood);
        CHECK (entry.theme.dark == spec.dark);
        CHECK (entry.theme.editorialHeadings == spec.editorialHeadings);
        CHECK (entry.theme.glow == spec.expectedGlow);
        CHECK (entry.glowRestored == spec.expectedGlow);
        CHECK_THAT (entry.theme.radius, Catch::Matchers::WithinAbs (spec.radius, 1e-9));
        CHECK_THAT (entry.theme.radiusSmall, Catch::Matchers::WithinAbs (spec.radiusSmall, 1e-9));
        CHECK (entry.contrast.passes());
        REQUIRE (entry.theme.colours.size() == kTokenCount);

        for (std::size_t t = 0; t < kTokenCount; ++t)
        {
            const char* tok = tokenNames[t];
            const bool isSoft = (std::string_view (tok) == "accentSoft");
            const auto expectedArgb = parseFileHex (spec.fileHex[t], isSoft);
            REQUIRE (expectedArgb.has_value());
            const auto actualArgb = entry.theme.colours.at (tok);
            CHECK (actualArgb == *expectedArgb);
            CHECK (formatFileHex (actualArgb, isSoft) == std::string (spec.fileHex[t]));
            ++totalTokensVerified;
        }

        // Portable export/round-trip must use a fresh user.<uuid> ID (never overwrite reserved factory ID)
        ThemeDocument portableCopy = entry.theme;
        portableCopy.id = deterministicFactoryCopyId (spec.id);
        CHECK (isUserThemeId (portableCopy.id));
        CHECK_FALSE (isReservedFactoryId (portableCopy.id));
        const auto serialized = serializeThemeJson (portableCopy);
        const auto reparsed = parseThemeJson (serialized, std::string (spec.id) + ".mrtheme.json");
        REQUIRE (reparsed.okWithContrast());
        REQUIRE (reparsed.theme.has_value());
        CHECK (canonicalContentEqual (portableCopy, *reparsed.theme));
        CHECK (serializeThemeJson (*reparsed.theme) == serialized);
    }
    CHECK (totalTokensVerified == 390u);

    // 2. Even with empty factory catalog, reserved factory IDs are still flagged and afterglow glow is restored
    const auto resNoFactories = parseLegacyReferenceJson (legacyPayload, {}, "Mr-Music-Studio-Built-In-Looks.json");
    REQUIRE (resNoFactories.ok());
    REQUIRE (resNoFactories.entries.size() == 10u);
    for (std::size_t i = 0; i < kOriginalLooks.size(); ++i)
    {
        CHECK (resNoFactories.entries[i].matchedFactoryId == true);
        CHECK (resNoFactories.entries[i].identicalToFactory == false);
        CHECK (resNoFactories.entries[i].theme.glow == kOriginalLooks[i].expectedGlow);
        CHECK (resNoFactories.entries[i].glowRestored == kOriginalLooks[i].expectedGlow);
    }
}
