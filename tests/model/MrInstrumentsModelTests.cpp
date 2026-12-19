#include <ms/model/GeneralMidi.h>
#include <ms/model/MrInstruments.h>
#include <ms/model/Project.h>

#include <catch2/catch_test_macros.hpp>

#include <set>

using namespace ms::model;
namespace mi = ms::model::instruments;

TEST_CASE ("I01: 258-row MrInstruments inventory validates counts, phases, 24 editor families and 22 post-filters", "[mrinstruments][I01]")
{
    const auto val = mi::validateRegistry();
    const std::string firstErr = val.errors.empty() ? std::string ("ok") : val.errors.front();
    INFO (firstErr);
    REQUIRE (val.ok);

    const auto c = mi::inventoryCounts();
    CHECK (c.total == 258);
    CHECK (c.existingBranded == 5);
    CHECK (c.originalLeads == 65);
    CHECK (c.phase1Leads == 13);
    CHECK (c.phase2Leads == 16);
    CHECK (c.phase3Leads == 36);
    CHECK (c.gmPrograms == 128);
    CHECK (c.drumShortcuts == 47);
    CHECK (c.gsKits == 13);

    // Every one of the 24 editor families is represented across the 65 leads.
    std::set<int> coveredEditors;
    for (const auto& d : mi::leads())
        coveredEditors.insert (static_cast<int> (d.editor));
    CHECK (coveredEditors.size() == static_cast<size_t> (mi::editorFamilyCount));

    // All 22 post-filter modes round-trip by stable ID.
    const auto& modes = mi::allPostFilterModes();
    REQUIRE (modes.size() == static_cast<size_t> (mi::postFilterModeCount));
    std::set<std::string> seenIds;
    for (const auto m : modes)
    {
        const std::string id = mi::postFilterId (m);
        CHECK (seenIds.insert (id).second);
        const auto back = mi::postFilterFromId (id);
        REQUIRE (back.has_value());
        CHECK (*back == m);
    }

    // Pilot lookups by family, ledger, and patch IDs.
    REQUIRE (mi::findLeadByFamily ("mr.pocket") != nullptr);
    CHECK (std::string (mi::findLeadByFamily ("mr.pocket")->ledgerId) == "P03");
    REQUIRE (mi::findLeadByLedger ("P01") != nullptr);
    CHECK (std::string (mi::findLeadByLedger ("P01")->displayName) == "Mr Ivory");
    REQUIRE (mi::findLeadByPatch ("mr.neon-mile.after-hours.v1") != nullptr);
    CHECK (std::string (mi::findLeadByPatch ("mr.neon-mile.after-hours.v1")->ledgerId) == "P20");
}

TEST_CASE ("I07: SoundBank selectors map 128 GM programs, 47 percussion keys and 13 sparse GS kits verbatim", "[mrinstruments][I07]")
{
    int gmSeen = 0, drumSeen = 0, kitSeen = 0;
    std::vector<int> actualKitPrograms;
    for (const auto& row : mi::inventory())
    {
        if (row.scope == mi::LedgerScope::gmProgram)
        {
            CHECK (row.bank == 0);
            CHECK (row.program == gmSeen);
            CHECK (row.designation == gm::soundName (0, gmSeen));
            ++gmSeen;
        }
        else if (row.scope == mi::LedgerScope::drumShortcut)
        {
            CHECK (row.bank == 128);
            CHECK (row.program == 0);
            CHECK (row.drumNote == 35 + drumSeen);
            CHECK (! row.designation.empty());
            ++drumSeen;
        }
        else if (row.scope == mi::LedgerScope::gsKit)
        {
            CHECK (row.bank == 128);
            actualKitPrograms.push_back (row.program);
            ++kitSeen;
        }
    }
    CHECK (gmSeen == 128);
    CHECK (drumSeen == 47);
    CHECK (kitSeen == 13);
    const std::vector<int> expectedKits { 0, 1, 2, 8, 16, 24, 25, 26, 32, 40, 48, 56, 127 };
    CHECK (actualKitPrograms == expectedKits);
}

TEST_CASE ("I04/I17: Section locks, semantic param IDs and offline content manifest validation", "[mrinstruments][I04][I17]")
{
    auto st = mi::defaultStateForFamily ("mr.pocket");
    REQUIRE_FALSE (st.missingDefinition);
    const auto presets = mi::presetsForFamily ("mr.pocket");
    REQUIRE (presets.size() >= 4);

    // Lock filter & FX, switch preset: filter & FX stay untouched while macros update.
    st.lockFilter = true;
    st.lockFx = true;
    st.voiceCutoffHz = 1234.0f;
    st.spaceMix = 0.77f;
    mi::applyPresetRespectingLocks (st, presets[2]);
    CHECK (st.patchId == presets[2].patchId);
    CHECK (st.voiceCutoffHz == 1234.0f);
    CHECK (st.spaceMix == 0.77f);

    // Unknown family becomes a safe silent placeholder, never silently rewritten.
    const auto missing = mi::defaultStateForFamily ("mr.future-uninstalled");
    CHECK (missing.missingDefinition);
    CHECK (missing.familyId == "mr.future-uninstalled");

    // Semantic automation IDs round-trip.
    for (int i = 0; i < mi::macroCount; ++i)
    {
        const auto id = mi::macroParamId (i);
        REQUIRE (mi::parseMacroParamId (id) == i);
    }
    CHECK_FALSE (mi::parseMacroParamId ("mr.macro.9").has_value());

    // Offline manifest validation rejects unsafe paths, bad digests and version mismatches.
    mi::ContentManifest good;
    good.packageId = "pkg.mr.ivory";
    good.patchId = "mr.ivory.felt-at-midnight.v1";
    good.schemaVersion = 1;
    good.contentRevision = "1.0.0";
    good.creator = "Danyel OZ";
    good.license = "Original / Redistribution-Cleared";
    good.files.push_back ({ "samples/c4_soft.wav", 4096, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef" });
    CHECK (mi::validateManifest (good, 1).ok);

    auto badTraversal = good;
    badTraversal.files[0].relativePath = "../escape.wav";
    CHECK_FALSE (mi::validateManifest (badTraversal, 1).ok);

    auto badAbs = good;
    badAbs.files[0].relativePath = "/etc/passwd";
    CHECK_FALSE (mi::validateManifest (badAbs, 1).ok);

    auto badHash = good;
    badHash.files[0].sha256 = "not-a-sha256";
    CHECK_FALSE (mi::validateManifest (badHash, 1).ok);

    auto badSchema = good;
    badSchema.schemaVersion = 99;
    CHECK_FALSE (mi::validateManifest (badSchema, 1).ok);
}
