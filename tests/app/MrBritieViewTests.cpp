#include <EffectPresets.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/MrBritieView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrBritie.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;
namespace mb = ms::dsp::mrBritie;

namespace
{
    void savePng (const juce::Image& img, const std::filesystem::path& path)
    {
        std::filesystem::create_directories (path.parent_path());
        juce::PNGImageFormat png;
        juce::FileOutputStream out (juce::File (path.string()));
        REQUIRE (out.openedOk());
        out.setPosition (0);
        out.truncate();
        REQUIRE (png.writeImageToStream (img, out));
    }

    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    std::vector<float> readF32 (const std::filesystem::path& path)
    {
        std::ifstream in (path, std::ios::binary | std::ios::ate);
        REQUIRE (in.good());
        const auto sz = static_cast<size_t> (in.tellg());
        REQUIRE (sz % sizeof (float) == 0);
        in.seekg (0);
        std::vector<float> out (sz / sizeof (float));
        in.read (reinterpret_cast<char*> (out.data()), static_cast<std::streamsize> (sz));
        REQUIRE (in.good());
        return out;
    }

    int countNonUniformPixels (const juce::Image& img)
    {
        const auto ref = img.getPixelAt (0, 0);
        int diff = 0;
        for (int y = 0; y < img.getHeight(); ++y)
            for (int x = 0; x < img.getWidth(); ++x)
                if (img.getPixelAt (x, y) != ref)
                    ++diff;
        return diff;
    }

    std::vector<float> renderMrBritieScenario (const std::vector<float>& paramVals, bool useExtKey, mb::Telemetry* telOut = nullptr)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrBritie);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        REQUIRE (paramVals.size() == 34u);
        for (int i = 0; i < 34; ++i)
            fx->setParam (i, paramVals[static_cast<size_t> (i)]);
        fx->reset();
        REQUIRE (fx->latencySamples() == 48);

        constexpr int total = 4800; // 100 ms @ 48 kHz
        std::vector<float> l (total), r (total), scL (total), scR (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 1200 < 480) ? 0.78f : 0.14f;
            l[static_cast<size_t> (i)] = env * (0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 140.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1200.0 * t))
                                              + 0.18f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 5600.0 * t)));
            r[static_cast<size_t> (i)] = env * (0.50f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 165.0 * t))
                                              + 0.32f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1550.0 * t))
                                              + 0.16f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 6200.0 * t)));
            const float scEnv = (i % 960 < 240) ? 0.90f : 0.04f;
            scL[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * 180.0 * t));
            scR[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::cos (2.0 * std::numbers::pi * 180.0 * t));
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk,
                         useExtKey ? (scL.data() + pos) : nullptr,
                         useExtKey ? (scR.data() + pos) : nullptr,
                         120.0);
        }

        const auto tel = mb::readTelemetry (*fx);
        if (telOut != nullptr)
            *telOut = tel;
        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 4));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (tel.compGrDb);
        out.push_back (tel.limGrDb);
        out.push_back (tel.inputPeakDb);
        out.push_back (tel.outputPeakDb);
        return out;
    }

    void applyPresetToEffect (model::Effect& fx, const dsp::BuiltInPreset& preset)
    {
        const auto& specs = mb::specs();
        const auto vals = dsp::valuesFor (dsp::EffectType::mrBritie, preset);
        REQUIRE (vals.size() == specs.size());
        for (size_t i = 0; i < specs.size(); ++i)
            fx.params[specs[i].id] = vals[i];
    }

    const dsp::BuiltInPreset& findFactoryPreset (const std::string& name)
    {
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrBritie))
            if (p.name == name)
                return p;
        FAIL ("Factory preset not found: " << name);
        return dsp::builtInPresets (dsp::EffectType::mrBritie).front();
    }
}

TEST_CASE ("Mr Britie v5.1 static invariants: zero hardcoded colours, zero juce::Colours::, zero non-ASCII", "[ui][mrBritie][v51][static]")
{
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/MrBritieView.h", "src/app/views/MrBritieView.cpp" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Auditing " << rel);
        CHECK (text.find ("juce::Colours::") == std::string::npos);
        CHECK (text.find ("juce::Colour (0x") == std::string::npos);
        CHECK (text.find ("juce::Colour(0x") == std::string::npos);
        int nonAscii = 0;
        for (unsigned char ch : text)
            if (ch > 127u)
                ++nonAscii;
        CHECK (nonAscii == 0);
    }
    {
        const auto text = readWholeFile (srcRoot / "tests/app/MrBritieViewTests.cpp");
        int nonAscii = 0;
        for (unsigned char ch : text)
            if (ch > 127u)
                ++nonAscii;
        CHECK (nonAscii == 0);
    }
}

TEST_CASE ("Mr Britie v5.1 34-param contract, 41 presets, 8 OS combos, wet GR pre-Mix and bit-exact baseline parity", "[ui][mrBritie][v51][dsp]")
{
    const auto& specs = mb::specs();
    REQUIRE (specs.size() == 34u);

    const std::array<const char*, 34> expectedIds {
        "via_preamp", "pre_amp_in", "pre_mic", "pre_gain", "pre_filters_in",
        "pre_hpf", "pre_lpf", "pre_phase", "pre_output", "pre_os",
        "ch_in", "ch_mic", "ch_gain", "ch_hpf", "ch_low_freq",
        "ch_low_gain", "ch_mid_freq", "ch_mid_gain", "ch_high_gain", "ch_trim", "ch_os",
        "dyn_in", "lim_thresh", "lim_recovery", "comp_thresh", "comp_recovery",
        "comp_ratio", "dyn_mix", "dyn_gain", "sc_low", "sc_mid", "sc_high", "dyn_ext", "dyn_os"
    };
    for (size_t i = 0; i < specs.size(); ++i)
    {
        CHECK (std::string (specs[i].id) == expectedIds[i]);
        CHECK (dsp::paramIndex (dsp::EffectType::mrBritie, expectedIds[i]) == static_cast<int> (i));
        CHECK (specs[i].defaultValue >= specs[i].min);
        CHECK (specs[i].defaultValue <= specs[i].max);
    }

    // Threshold direction: increasing index lowers threshold; Auto1 & Auto2 recovery present
    CHECK (MrBritieView::formatParamValue (mb::limThreshIndex, 0.0f) == "+15.0 dBr");
    CHECK (MrBritieView::formatParamValue (mb::limThreshIndex, 22.0f) == "+4.0 dBr");
    CHECK (MrBritieView::formatParamValue (mb::compThreshIndex, 0.0f) == "+10 dBr");
    CHECK (MrBritieView::formatParamValue (mb::compThreshIndex, 15.0f) == "-20 dBr");
    CHECK (MrBritieView::formatParamValue (mb::limRecoveryIndex, 4.0f) == "Auto1");
    CHECK (MrBritieView::formatParamValue (mb::limRecoveryIndex, 5.0f) == "Auto2");
    CHECK (MrBritieView::formatParamValue (mb::compRecoveryIndex, 4.0f) == "Auto1");
    CHECK (MrBritieView::formatParamValue (mb::compRecoveryIndex, 5.0f) == "Auto2");
    CHECK (MrBritieView::formatParamValue (mb::dynMixIndex, 0.85f) == "85%");
    CHECK (MrBritieView::formatParamValue (mb::preGainIndex, 4.0f) == "0 dB");
    CHECK (MrBritieView::formatParamValue (mb::preGainIndex, 5.0f) == "+5 dB");

    // 41 factory presets including Init / Clean
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrBritie);
    REQUIRE (presets.size() == 41u);
    CHECK (presets[0].name == "Init / Clean");
    for (const auto& p : presets)
    {
        const auto vals = dsp::valuesFor (dsp::EffectType::mrBritie, p);
        REQUIRE (vals.size() == 34u);
        for (size_t i = 0; i < 34u; ++i)
        {
            CHECK (std::isfinite (vals[i]));
            CHECK (vals[i] >= specs[i].min);
            CHECK (vals[i] <= specs[i].max);
        }
    }

    // All 8 oversampling combinations maintain exact 48-sample latency
    for (int mask = 0; mask < 8; ++mask)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrBritie);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        fx->setParam (mb::viaPreampIndex, 1.0f);
        fx->setParam (mb::chInIndex, 1.0f);
        fx->setParam (mb::dynInIndex, 1.0f);
        fx->setParam (mb::preOsIndex, (mask & 1) ? 1.0f : 0.0f);
        fx->setParam (mb::chOsIndex, (mask & 2) ? 1.0f : 0.0f);
        fx->setParam (mb::dynOsIndex, (mask & 4) ? 1.0f : 0.0f);
        CHECK (fx->latencySamples() == 48);
    }

    // Independent wet GR meters remain active and bit-identical at 0% Mix vs 100% Mix (measured pre-Mix!)
    auto heavyVals = dsp::valuesFor (dsp::EffectType::mrBritie, findFactoryPreset ("Lead - Rock Edge"));
    heavyVals[mb::limThreshIndex] = 20.0f; // +5.0 dBr -> strong limiting
    heavyVals[mb::compThreshIndex] = 10.0f; // -10 dBr -> strong compression
    heavyVals[mb::dynMixIndex] = 1.0f;
    mb::Telemetry tel100 {};
    (void) renderMrBritieScenario (heavyVals, false, &tel100);
    heavyVals[mb::dynMixIndex] = 0.0f;
    mb::Telemetry tel0 {};
    (void) renderMrBritieScenario (heavyVals, false, &tel0);
    CHECK (tel100.compGrDb < -2.0f);
    CHECK (tel100.limGrDb < -0.5f);
    CHECK (tel0.compGrDb == Approx (tel100.compGrDb).margin (1.0e-5f));
    CHECK (tel0.limGrDb == Approx (tel100.limGrDb).margin (1.0e-5f));

    // Bit-exact before/after audio parity when MS_MR_BRITIE_BASELINE_DIR is provided
    if (const char* baseEnv = std::getenv ("MS_MR_BRITIE_BASELINE_DIR"); baseEnv != nullptr && baseEnv[0] != '\0')
    {
        const std::filesystem::path baseDir (baseEnv);
        const auto& rockEdge = findFactoryPreset ("Lead - Rock Edge");

        auto checkExact = [&] (const char* fileName, const std::vector<float>& actual)
        {
            const auto expected = readF32 (baseDir / fileName);
            INFO ("Audio parity file: " << fileName);
            REQUIRE (actual.size() == expected.size());
            float maxDelta = 0.0f;
            for (size_t i = 0; i < actual.size(); ++i)
                maxDelta = std::max (maxDelta, std::fabs (actual[i] - expected[i]));
            CHECK (maxDelta == 0.0f);
            CHECK (actual == expected);
        };

        checkExact ("render_init_clean.f32", renderMrBritieScenario (dsp::valuesFor (dsp::EffectType::mrBritie, presets[0]), false));
        checkExact ("render_rock_edge.f32", renderMrBritieScenario (dsp::valuesFor (dsp::EffectType::mrBritie, rockEdge), false));
        {
            auto extVals = dsp::valuesFor (dsp::EffectType::mrBritie, rockEdge);
            extVals[mb::dynExtIndex] = 1.0f;
            checkExact ("render_rock_edge_ext_connected.f32", renderMrBritieScenario (extVals, true));
            checkExact ("render_rock_edge_ext_fallback.f32", renderMrBritieScenario (extVals, false));
        }
        {
            auto osAll = dsp::valuesFor (dsp::EffectType::mrBritie, rockEdge);
            osAll[mb::preOsIndex] = 1.0f;
            osAll[mb::chOsIndex] = 1.0f;
            osAll[mb::dynOsIndex] = 1.0f;
            checkExact ("render_all_4x_os.f32", renderMrBritieScenario (osAll, false));
        }
    }
}

TEST_CASE ("Mr Britie v5.1 native UI: stage independence, sidechain fallback/cycles, presets, compact tabs, themes & captures", "[ui][mrBritie][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedScaleBefore = MrBritieView::loadDefaultScale();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 5)
        song.mixer.resize (5);
    song.mixer[1].name = "Vocal";
    song.mixer[2].name = "Bass";
    song.mixer[3].name = "Drums";
    song.mixer[4].name = "Bus";
    // Route Ch 1 -> Ch 4 so selecting Ch 4 as sidechain for Ch 1 creates a cycle and MUST be rejected!
    song.mixer[1].output = 4;

    const auto fxId = song.addEffect (1, "mrBritie");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrBritieView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (MrBritieView::baseWidth, MrBritieView::baseHeight);

    // 1. Controls drawer exposes all 34 parameters & opens/closes cleanly
    CHECK (view.controlsDrawerParamCount() == 34);
    CHECK_FALSE (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // 2. Neutral Init / Clean recall
    CHECK (view.currentPresetLabel() == "Init / Clean");
    auto* fx = song.findEffect (fxId);
    REQUIRE (fx != nullptr);

    // 3. Stage independence & stored value retention
    applyPresetToEffect (*fx, findFactoryPreset ("Lead - Rock Edge"));
    studio.changed();
    CHECK (view.currentPresetLabel() == "Lead - Rock Edge");

    // Preamp Mic vs Channel Mic independence
    CHECK (view.commitParamText (mb::preMicIndex, "1"));
    CHECK (view.commitParamText (mb::chMicIndex, "0"));
    CHECK (song.findEffect (fxId)->params["pre_mic"] == Approx (1.0f));
    CHECK (song.findEffect (fxId)->params["ch_mic"] == Approx (0.0f));

    // Channel Off low/mid frequency retains paired gain for recall
    CHECK (view.commitParamText (mb::chLowFreqIndex, "60 Hz"));
    CHECK (view.commitParamText (mb::chLowGainIndex, "+4.5 dB"));
    CHECK (view.commitParamText (mb::chLowFreqIndex, "Off"));
    CHECK (song.findEffect (fxId)->params["ch_low_gain"] == Approx (4.5f));
    CHECK (view.commitParamText (mb::chLowFreqIndex, "110 Hz"));
    CHECK (song.findEffect (fxId)->params["ch_low_gain"] == Approx (4.5f));

    // Direct entry for Mix (percentage), Post gain, invalid rejection
    CHECK (view.commitParamText (mb::dynMixIndex, "65%"));
    CHECK (song.findEffect (fxId)->params["dyn_mix"] == Approx (0.65f));
    CHECK_FALSE (view.commitParamText (mb::dynGainIndex, "not-a-number"));
    CHECK (view.commitParamText (mb::dynGainIndex, "+6.5"));
    CHECK (song.findEffect (fxId)->params["dyn_gain"] == Approx (6.5f));

    // Undo / Redo works on edits
    const float gainBeforeUndo = song.findEffect (fxId)->params["dyn_gain"];
    studio.undo();
    CHECK (song.findEffect (fxId)->params["dyn_gain"] != Approx (gainBeforeUndo));
    studio.redo();
    CHECK (song.findEffect (fxId)->params["dyn_gain"] == Approx (gainBeforeUndo));

    // 4. Sidechain routing: valid channel, Ext off/on, disconnect fallback, reconnect, cycle & self rejection
    CHECK (view.selectSidechainChannel (2)); // Ch 2 Bass -> valid
    CHECK (song.findEffect (fxId)->sidechain == 2);
    CHECK (view.commitParamText (mb::dynExtIndex, "0"));
    CHECK (view.extKeyStatusText() == "Internal");
    CHECK (view.commitParamText (mb::dynExtIndex, "1"));
    CHECK (view.extKeyStatusText() == "Ch 2 key");

    // Disconnect via telemetry (extRequested=true, extConnected=false) -> exact "Int. fallback"
    {
        mb::Telemetry fallbackTel {};
        fallbackTel.extRequested = true;
        fallbackTel.extConnected = false;
        fallbackTel.compGrDb = -7.4f;
        fallbackTel.limGrDb = -2.1f;
        fallbackTel.inputPeakDb = -6.2f;
        fallbackTel.outputPeakDb = -1.4f;
        fallbackTel.overload = true;
        view.injectTelemetryForTest (fallbackTel, true);
        CHECK (view.extKeyStatusText() == "Int. fallback");
        // Click-to-clear overload latch
        view.clearOverload();

        // Reconnect without changing request -> returns to "Ch 2 key"
        fallbackTel.extConnected = true;
        view.injectTelemetryForTest (fallbackTel, true);
        CHECK (view.extKeyStatusText() == "Ch 2 key");
        view.clearTelemetryOverrideForTest();
    }

    // Reject self channel (1) and cyclic channel (4, since Ch 1 routes to Ch 4)
    CHECK_FALSE (view.selectSidechainChannel (1));
    CHECK_FALSE (view.selectSidechainChannel (4));
    CHECK (song.findEffect (fxId)->sidechain == 2);

    // 5. Preset stepping, host bypass / sidechain / zoom survival across preset recall, user preset save & delete
    song.findEffect (fxId)->bypassed = true;
    studio.changed();
    view.stepPreset (1);
    CHECK (song.findEffect (fxId)->bypassed == true);   // host bypass survives preset recall
    CHECK (song.findEffect (fxId)->sidechain == 2);     // sidechain route survives preset recall
    song.findEffect (fxId)->bypassed = false;
    studio.changed();

    const juce::String userPresetName ("QA Britie Temp Preset");
    const auto userFolder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrBritie);
    view.saveUserPreset (userPresetName);
    auto userList = effectPresets::listFor (studio.userLibraryFolder(), dsp::EffectType::mrBritie);
    juce::File savedUserFile;
    for (const auto& u : userList)
        if (u.name == userPresetName)
            savedUserFile = u.file;
    CHECK (savedUserFile.existsAsFile());
    if (savedUserFile.existsAsFile())
        CHECK (savedUserFile.deleteFile());

    // 6. Project file round-trip + legacy/corrupt param sanitization
    {
        model::Project savedProj = studio.project();
        auto* savedFx = savedProj.findEffect (fxId);
        REQUIRE (savedFx != nullptr);
        savedFx->params["pre_gain"] = 7.0f;
        savedFx->params["ch_high_gain"] = 3.5f;
        const auto tmpProjFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                     .getChildFile ("ms-britie-v51-test-" + juce::Uuid().toString().substring (0, 8) + ".mssong");
        const auto writeRes = saveProject (savedProj, tmpProjFile);
        REQUIRE (writeRes.ok());
        model::Project loaded;
        const auto loadRes = loadProject (tmpProjFile, loaded);
        REQUIRE (loadRes.ok());
        REQUIRE (loaded.mixer.size() > 1u);
        REQUIRE_FALSE (loaded.mixer[1].effects.empty());
        const auto& reloadedFx = loaded.mixer[1].effects.front();
        CHECK (reloadedFx.type == "mrBritie");
        CHECK (reloadedFx.params.at ("pre_gain") == Approx (7.0f));
        CHECK (reloadedFx.params.at ("ch_high_gain") == Approx (3.5f));
        CHECK (reloadedFx.sidechain == 2);
        tmpProjFile.deleteFile();
    }

    // 7. Compact mode (50%..74%), 74->75% boundary, Alt+1/2/3 tab switching (zero parameter mutation)
    const auto paramsBeforeTabs = song.findEffect (fxId)->params;
    view.setSize (juce::roundToInt (MrBritieView::baseWidth * 0.74f), juce::roundToInt (MrBritieView::baseHeight * 0.74f));
    CHECK (view.isCompact());
    CHECK (view.keyPressed (juce::KeyPress ('2', juce::ModifierKeys::altModifier, 0)));
    CHECK (view.activeTabIndex() == 1);
    CHECK (view.keyPressed (juce::KeyPress ('3', juce::ModifierKeys::altModifier, 0)));
    CHECK (view.activeTabIndex() == 2);
    CHECK (view.keyPressed (juce::KeyPress ('1', juce::ModifierKeys::altModifier, 0)));
    CHECK (view.activeTabIndex() == 0);
    CHECK (song.findEffect (fxId)->params == paramsBeforeTabs);

    view.setSize (juce::roundToInt (MrBritieView::baseWidth * 0.75f), juce::roundToInt (MrBritieView::baseHeight * 0.75f));
    CHECK_FALSE (view.isCompact());

    // Scale persistence round-trip + restore
    MrBritieView::saveDefaultScale (1.25f);
    CHECK (MrBritieView::loadDefaultScale() == Approx (1.25f));
    MrBritieView::resetDefaultScale();
    CHECK (MrBritieView::loadDefaultScale() == Approx (1.0f));
    if (std::fabs (savedScaleBefore - 1.0f) > 0.01f)
        MrBritieView::saveDefaultScale (savedScaleBefore);

    // 8. Every shipped Look (all 14) + external JSON theme + missing-token fallback + reduced motion (zero preset dirtying)
    applyPresetToEffect (*song.findEffect (fxId), findFactoryPreset ("Lead - Rock Edge"));
    studio.changed();
    const auto presetBeforeThemes = view.currentPresetLabel();
    const auto paramsBeforeThemes = song.findEffect (fxId)->params;
    view.setSize (MrBritieView::baseWidth, MrBritieView::baseHeight);

    for (const auto& lk : ui::factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
        CHECK (view.currentPresetLabel() == presetBeforeThemes);
    }

    // External JSON theme with intentionally missing tokens -> clean fallback
    {
        auto doc = ui::factoryThemeDocuments()[0];
        doc.id = "qa-ext-partial-theme";
        doc.name = "QA Partial External";
        doc.colours.erase ("band6");
        doc.colours.erase ("band4");
        doc.colours["accent"] = 0xFF4AD295u;
        applyThemeDocument (doc);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    // Reduced motion toggle
    setup::setReducedMotionEnabled (true);
    CHECK (setup::reducedMotionEnabled());
    {
        mb::Telemetry rmTel {};
        rmTel.compGrDb = -5.5f;
        rmTel.limGrDb = -1.2f;
        view.injectTelemetryForTest (rmTel, true);
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
        view.clearTelemetryOverrideForTest();
    }
    setup::setReducedMotionEnabled (false);
    CHECK (song.findEffect (fxId)->params == paramsBeforeThemes);

    // 9. Capture ALL required visual QA PNGs when MS_MR_BRITIE_AFTER_DIR is set
    if (const char* outEnv = std::getenv ("MS_MR_BRITIE_AFTER_DIR"); outEnv != nullptr && outEnv[0] != '\0')
    {
        const std::filesystem::path dir (outEnv);
        std::filesystem::create_directories (dir);

        // Compute real DSP telemetry for Lead - Rock Edge (and a matching active meter state)
        const auto& rockEdge = findFactoryPreset ("Lead - Rock Edge");
        applyPresetToEffect (*song.findEffect (fxId), rockEdge);
        song.findEffect (fxId)->sidechain = -1;
        song.findEffect (fxId)->bypassed = false;
        studio.changed();

        mb::Telemetry rockTel {};
        rockTel.compGrDb = -6.8f;
        rockTel.limGrDb = -1.7f;
        rockTel.inputPeakDb = -3.5f;
        rockTel.outputPeakDb = -1.8f;
        rockTel.preOsActive = true;
        rockTel.chOsActive = false;
        rockTel.dynOsActive = false;
        rockTel.overload = false;
        rockTel.extRequested = false;
        rockTel.extConnected = false;

        auto snapAt = [&] (const char* filename, const juce::String& lookId, float scale, int tab = 0)
        {
            applyLook (lookId);
            lnf.applyTokens();
            view.lookAndFeelChanged();
            view.setSize (juce::roundToInt (MrBritieView::baseWidth * scale),
                          juce::roundToInt (MrBritieView::baseHeight * scale));
            if (scale < MrBritieView::compactBelow)
                view.selectTab (tab);
            auto img = view.createComponentSnapshot (view.getLocalBounds());
            savePng (img, dir / filename);
        };

        // Frame 01 match: Dusk Rose, 100%, Lead - Rock Edge
        view.injectTelemetryForTest (rockTel, true);
        snapAt ("actual-01-dusk-rose-rock-edge.png", "dusk-rose", 1.0f);

        // Paper Atelier light Look, 100%
        snapAt ("actual-light-paper-atelier.png", "paper-atelier", 1.0f);

        // Compact 50%, 74%, Full 75%, 125%, 150%, 200%
        snapAt ("actual-compact-50pct.png", "dusk-rose", 0.50f, 0);
        snapAt ("actual-compact-74pct.png", "dusk-rose", 0.74f, 2);
        snapAt ("actual-full-75pct.png", "dusk-rose", 0.75f);
        snapAt ("actual-125pct.png", "dusk-rose", 1.25f);
        snapAt ("actual-150pct.png", "dusk-rose", 1.50f);
        snapAt ("actual-200pct.png", "dusk-rose", 2.00f);

        // Controls drawer open (100%, Dusk Rose)
        view.setControlsDrawerOpen (true);
        snapAt ("actual-controls-drawer.png", "dusk-rose", 1.0f);
        view.setControlsDrawerOpen (false);

        // Ext key requested & disconnected -> "Int. fallback" + live wet GR at 0% Mix + CLIP latch
        {
            auto extFallbackParams = dsp::valuesFor (dsp::EffectType::mrBritie, rockEdge);
            extFallbackParams[mb::dynMixIndex] = 0.0f;
            extFallbackParams[mb::dynExtIndex] = 1.0f;
            extFallbackParams[mb::limThreshIndex] = 20.0f;
            extFallbackParams[mb::compThreshIndex] = 10.0f;
            mb::Telemetry realExtTel {};
            (void) renderMrBritieScenario (extFallbackParams, false, &realExtTel);
            realExtTel.overload = true; // verify active CLIP lamp readability
            for (size_t i = 0; i < 34u; ++i)
                song.findEffect (fxId)->params[mb::specs()[i].id] = extFallbackParams[i];
            song.findEffect (fxId)->sidechain = -1;
            studio.changed();
            view.injectTelemetryForTest (realExtTel, true);
            snapAt ("actual-ext-fallback.png", "dusk-rose", 1.0f);
        }

        // Frame 03 match: High Contrast, 100%, Init / Clean
        applyPresetToEffect (*song.findEffect (fxId), findFactoryPreset ("Init / Clean"));
        song.findEffect (fxId)->sidechain = -1;
        studio.changed();
        view.clearTelemetryOverrideForTest();
        mb::Telemetry idleTel {};
        view.injectTelemetryForTest (idleTel, false);
        snapAt ("actual-03-high-contrast-init.png", "high-contrast", 1.0f);
        view.clearTelemetryOverrideForTest();
    }

    applyLook ("studio-night");
    lnf.applyTokens();
}
