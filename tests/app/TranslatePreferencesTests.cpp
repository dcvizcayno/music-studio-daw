#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "TranslatePreferences.h"

TEST_CASE ("Mr Translate preferences round-trip A/B banks, directional copy, and user presets without live state", "[setup][translate][ux05]")
{
    ms::app::TranslatePreferences prefs;
    prefs.activeBank = 0;
    prefs.banks[0].deviceKey = "phone";
    prefs.banks[0].presetKey = "phone";
    prefs.banks[0].profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::phone).profile;
    prefs.banks[0].profile.levelDb = -3.5f;

    prefs.banks[1].deviceKey = "car";
    prefs.banks[1].presetKey = "car";
    prefs.banks[1].profile = ms::dsp::translateFactoryPreset (ms::dsp::TranslateFactoryId::car).profile;
    prefs.banks[1].profile.levelDb = 1.5f;

    ms::app::TranslateUserPreset up;
    up.id = "my-club-check";
    up.name = "My Club Check";
    up.deviceKey = "car";
    up.profile = prefs.banks[1].profile;
    up.profile.bassDb = 6.5f;
    prefs.userPresets.push_back (up);

    const auto json = ms::app::serializeTranslatePreferences (prefs);
    // Live audition state, file paths, and speaker assignments MUST NEVER be persisted!
    CHECK_FALSE (json.contains ("\"active\""));
    CHECK_FALSE (json.contains ("\"source\""));
    CHECK_FALSE (json.contains ("\"filePath\""));
    CHECK_FALSE (json.contains ("\"outputPair\""));

    const auto loaded = ms::app::parseTranslatePreferences (json);
    CHECK (loaded == prefs);

    // Directional copy A -> B overwrites B only, preserving A untouched.
    auto copyTest = loaded;
    copyTest.activeBank = 0;
    copyTest.copyActiveBankToOther();
    CHECK (copyTest.banks[0] == loaded.banks[0]);
    CHECK (copyTest.banks[1] == loaded.banks[0]);

    // Directional copy B -> A overwrites A only, preserving B untouched.
    auto copyBack = loaded;
    copyBack.activeBank = 1;
    copyBack.copyActiveBankToOther();
    CHECK (copyBack.banks[1] == loaded.banks[1]);
    CHECK (copyBack.banks[0] == loaded.banks[1]);

    // Malformed / out-of-range JSON sanitizes safely.
    const auto clamped = ms::app::parseTranslatePreferences (
        R"({"version":99,"activeBank":5,"banks":[{"deviceKey":"unknown","profile":{"lowCutHz":9999,"highCutHz":10,"widthPct":-50,"levelDb":42}}]})");
    CHECK (clamped.activeBank == 0);
    CHECK (clamped.banks[0].deviceKey == "full_range");
    CHECK (clamped.banks[0].profile.lowCutHz == Catch::Approx (550.0f));
    CHECK (clamped.banks[0].profile.highCutHz == Catch::Approx (3000.0f));
    CHECK (clamped.banks[0].profile.widthPct == Catch::Approx (0.0f));
    CHECK (clamped.banks[0].profile.levelDb == Catch::Approx (6.0f));
}
