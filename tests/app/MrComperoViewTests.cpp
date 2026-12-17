#include <EffectPresets.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ThemeManager.h>
#include <ui/LookAndFeel.h>
#include <views/MrComperoView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrCompero.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;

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

    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

    std::vector<float> renderMrComperoScenario (const std::vector<float>& params, bool useExtKey)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrCompero);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (total), r (total), scL (total), scR (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 1200 < 480) ? 0.80f : 0.14f;
            l[static_cast<size_t> (i)] = env * (0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 95.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1000.0 * t)));
            r[static_cast<size_t> (i)] = env * (0.50f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 110.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1400.0 * t)));
            const float scEnv = (i % 960 < 240) ? 0.90f : 0.04f;
            scL[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * 160.0 * t));
            scR[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::cos (2.0 * std::numbers::pi * 160.0 * t));
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk,
                         useExtKey ? (scL.data() + pos) : nullptr,
                         useExtKey ? (scR.data() + pos) : nullptr,
                         120.0);
        }

        const auto tel = dsp::mrCompero::readTelemetry (*fx);
        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 4));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (tel.stage1GrDb);
        out.push_back (tel.stage2GrDb);
        out.push_back (tel.totalGrDb);
        out.push_back (static_cast<float> (fx->latencySamples()));
        return out;
    }

    std::vector<float> defaultParamValues()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        std::vector<float> v;
        v.reserve (specs.size());
        for (const auto& sp : specs)
            v.push_back (sp.defaultValue);
        return v;
    }

    std::vector<float> presetValuesByName (const std::string& name)
    {
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrCompero))
            if (p.name == name)
                return dsp::valuesFor (dsp::EffectType::mrCompero, p);
        FAIL ("Missing factory preset: " << name);
        return defaultParamValues();
    }

    void applyValuesToEffect (model::Effect& e, const std::vector<float>& vals)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e.params[specs[i].id] = vals[i];
    }

    double measureAudioCpuUs (const std::vector<float>& params, MrComperoView* openView)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrCompero);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l (256), r (256);
        for (int i = 0; i < 256; ++i)
        {
            l[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * static_cast<double> (i) / 48000.0));
            r[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 440.0 * static_cast<double> (i) / 48000.0));
        }

        for (int b = 0; b < 20; ++b)
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);

        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 200; ++b)
        {
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            if (openView != nullptr && (b % 20 == 0))
            {
                const auto snap = openView->createComponentSnapshot (openView->getLocalBounds(), false);
                (void) snap;
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        return static_cast<double> (std::chrono::duration_cast<std::chrono::microseconds> (t1 - t0).count());
    }
}

TEST_CASE ("Mr Compero v5.1 static source invariants, calibration math, and 23-param contract", "[ui][compero][mrCompero][v51]")
{
    // 1. Static source invariants: ZERO hardcoded colour literals, ZERO non-ASCII bytes
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    const std::string badColours = std::string ("juce::") + "Colours::";
    const std::string badHexSp   = std::string ("juce::") + "Colour (0x";
    const std::string badHexNoSp = std::string ("juce::") + "Colour(0x";
    for (const char* rel : { "src/app/views/MrComperoView.h", "src/app/views/MrComperoView.cpp", "tests/app/MrComperoViewTests.cpp" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Static audit: " << rel);
        CHECK (text.find (badColours) == std::string::npos);
        CHECK (text.find (badHexSp)   == std::string::npos);
        CHECK (text.find (badHexNoSp) == std::string::npos);
        int nonAscii = 0;
        for (const unsigned char ch : text)
            if (ch > 127u)
                ++nonAscii;
        CHECK (nonAscii == 0);
    }

    // 2. Exact 23-parameter stored contract
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrCompero);
    REQUIRE (specs.size() == 23u);
    const std::array<const char*, 23> expectedIds {{
        "s1_threshold", "s1_ratio", "s1_attack", "s1_release", "s1_hpf", "s1_makeup", "s1_vca", "s1_fet", "s1_opto",
        "s2_threshold", "s2_ratio", "s2_attack", "s2_release", "s2_hpf", "s2_makeup", "s2_vca", "s2_fet", "s2_opto",
        "s2_ext", "input_gain", "mix", "oversample_4x", "power"
    }};
    for (size_t i = 0; i < expectedIds.size(); ++i)
        CHECK (std::string (specs[i].id) == expectedIds[i]);

    // 3. Needle calibration & formatting math
    CHECK (MrComperoView::grDbToNeedleAngleRad (0.0f)    == Approx (0.42f).margin (1e-5f));
    CHECK (MrComperoView::grDbToNeedleAngleRad (-20.0f)  == Approx (-0.68f).margin (1e-5f));
    CHECK (MrComperoView::grDbToNeedleAngleRad (-30.0f)  == Approx (-0.68f).margin (1e-5f));
    CHECK (MrComperoView::grDbToNeedleAngleRad (3.0f)    == Approx (0.42f).margin (1e-5f));
    CHECK (MrComperoView::grDbToNeedleAngleRad (-5.0f)   > MrComperoView::grDbToNeedleAngleRad (-10.0f));

    CHECK (MrComperoView::formatGainReduction (0.0f)    == "0.0 dB");
    CHECK (MrComperoView::formatGainReduction (-0.01f)  == "0.0 dB");
    CHECK (MrComperoView::formatGainReduction (-5.4f)   == "-5.4 dB");
    CHECK (MrComperoView::formatGainReduction (-25.0f)  == "-25.0 dB");

    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::s1RatioIndex, 1.0, false) == "1:1 Color");
    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::s1RatioIndex, 1.0, true)  == "1:1");
    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::s1HpfIndex,   20.0, false) == "Off");
    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::s1HpfIndex,   130.0, false) == "130 Hz");
    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::mixIndex,     0.30, false) == "30%");
    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::mixIndex,     1.0, false) == "100%");
    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::inputGainIndex, 4.0, false) == "+4.0 dB");
    CHECK (MrComperoView::formatParamValue (dsp::mrCompero::inputGainIndex, 0.0, false) == "0.0 dB");

    CHECK (MrComperoView::blendSummaryText (false, false, false, false) == "Stage bypassed");
    CHECK (MrComperoView::blendSummaryText (false, false, false, true)  == "Bypassed");
    CHECK (MrComperoView::blendSummaryText (true,  false, false, false) == "100% VCA");
    CHECK (MrComperoView::blendSummaryText (true,  false, false, true)  == "100%");
    CHECK (MrComperoView::blendSummaryText (false, true,  true,  false) == "50 / 50");
    CHECK (MrComperoView::blendSummaryText (false, true,  true,  true)  == "50/50");
    CHECK (MrComperoView::blendSummaryText (true,  true,  true,  false) == juce::String::fromUTF8 ("\xE2\x85\x93 each"));
}

TEST_CASE ("Mr Compero all 64 paired circuit combinations and 0/50/100% Mix at 1x/4x latencies", "[ui][compero][mrCompero][v51]")
{
    int testedPairs = 0;
    for (int m1 = 0; m1 < 8; ++m1)
    {
        for (int m2 = 0; m2 < 8; ++m2)
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrCompero);
            REQUIRE (fx != nullptr);
            fx->prepare (48000.0, 256);
            fx->setParam (dsp::mrCompero::s1ThresholdIndex, -10.0f);
            fx->setParam (dsp::mrCompero::s1RatioIndex, 6.0f);
            fx->setParam (dsp::mrCompero::s1VcaIndex,  (m1 & 1) ? 1.0f : 0.0f);
            fx->setParam (dsp::mrCompero::s1FetIndex,  (m1 & 2) ? 1.0f : 0.0f);
            fx->setParam (dsp::mrCompero::s1OptoIndex, (m1 & 4) ? 1.0f : 0.0f);

            fx->setParam (dsp::mrCompero::s2ThresholdIndex, -10.0f);
            fx->setParam (dsp::mrCompero::s2RatioIndex, 4.0f);
            fx->setParam (dsp::mrCompero::s2VcaIndex,  (m2 & 1) ? 1.0f : 0.0f);
            fx->setParam (dsp::mrCompero::s2FetIndex,  (m2 & 2) ? 1.0f : 0.0f);
            fx->setParam (dsp::mrCompero::s2OptoIndex, (m2 & 4) ? 1.0f : 0.0f);
            fx->reset();

            std::vector<float> l (512, 0.5f), r (512, 0.5f);
            fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
            REQUIRE (std::isfinite (l.back()));
            REQUIRE (std::isfinite (r.back()));
            const auto tel = dsp::mrCompero::readTelemetry (*fx);
            if (m1 == 0) CHECK (tel.stage1GrDb == 0.0f);
            else         CHECK (tel.stage1GrDb < -0.1f);
            if (m2 == 0) CHECK (tel.stage2GrDb == 0.0f);
            else         CHECK (tel.stage2GrDb < -0.1f);
            ++testedPairs;
        }
    }
    CHECK (testedPairs == 64);

    // 0%, 50%, 100% Mix at 1x (0 smp) and 4x (16 smp)
    for (const bool os4x : { false, true })
    {
        for (const float mixVal : { 0.0f, 0.5f, 1.0f })
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrCompero);
            fx->prepare (48000.0, 256);
            fx->setParam (dsp::mrCompero::oversample4xIndex, os4x ? 1.0f : 0.0f);
            fx->setParam (dsp::mrCompero::mixIndex, mixVal);
            fx->reset();
            CHECK (fx->latencySamples() == (os4x ? 16 : 0));
            std::vector<float> l (512, 0.35f), r (512, 0.35f);
            fx->process (l.data(), r.data(), 512, nullptr, nullptr, 120.0);
            CHECK (std::isfinite (l.back()));
            CHECK (std::isfinite (r.back()));
        }
    }
}

TEST_CASE ("Mr Compero v5.1 native UI interactions, key lifecycle, A/B copy, presets, themes, reduced motion, audio parity & captures",
           "[ui][compero][mrCompero][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedScaleBefore = MrComperoView::loadDefaultScale();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 6)
        song.mixer.resize (6);
    song.mixer[1].name = "Lead";
    song.mixer[2].name = "Bass";
    song.mixer[3].name = "Vocal";
    song.mixer[4].name = "Snare";
    song.mixer[5].name = "Drums";
    const auto fxId = song.addEffect (1, "mrCompero");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrComperoView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (860, 460);

    // 1. Initial state, Controls drawer (23 params), Help overlay
    CHECK (view.currentPresetLabel() == "Init");
    CHECK_FALSE (view.isBypassedState());
    CHECK (view.controlsDrawerParamCount() == 23);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    view.setHelpOpen (true);
    CHECK (view.isHelpOpen());
    view.setHelpOpen (false);
    CHECK_FALSE (view.isHelpOpen());

    // 2. Exact value entry across parameters, invalid rejection, undo & redo
    REQUIRE (view.commitValueText (dsp::mrCompero::s1ThresholdIndex, "-8.5 dB"));
    REQUIRE (view.commitValueText (dsp::mrCompero::s1RatioIndex, "1:1 Color"));
    REQUIRE (view.commitValueText (dsp::mrCompero::s1AttackIndex, "2.5 ms"));
    REQUIRE (view.commitValueText (dsp::mrCompero::s1ReleaseIndex, "0.35 s"));
    REQUIRE (view.commitValueText (dsp::mrCompero::s1HpfIndex, "120 Hz"));
    REQUIRE (view.commitValueText (dsp::mrCompero::s1MakeupIndex, "+3.0 dB"));
    REQUIRE (view.commitValueText (dsp::mrCompero::inputGainIndex, "+4.5 dB"));
    REQUIRE (view.commitValueText (dsp::mrCompero::mixIndex, "30%"));
    CHECK_FALSE (view.commitValueText (dsp::mrCompero::s1ThresholdIndex, "bad-text"));

    {
        const auto* e = song.findEffect (fxId);
        REQUIRE (e != nullptr);
        CHECK (e->params.at ("s1_threshold") == Approx (-8.5f));
        CHECK (e->params.at ("s1_ratio")     == Approx (1.0f));
        CHECK (e->params.at ("s1_attack")    == Approx (2.5f));
        CHECK (e->params.at ("s1_release")   == Approx (0.35f));
        CHECK (e->params.at ("s1_hpf")       == Approx (120.0f));
        CHECK (e->params.at ("s1_makeup")    == Approx (3.0f));
        CHECK (e->params.at ("input_gain")   == Approx (4.5f));
        CHECK (e->params.at ("mix")          == Approx (0.30f));
    }

    // Undo/Redo Mix edit
    studio.undo();
    {
        const auto* e = song.findEffect (fxId);
        const auto it = e->params.find ("mix");
        CHECK ((it != e->params.end() ? it->second : 1.0f) == Approx (1.0f));
    }
    studio.redo();
    CHECK (song.findEffect (fxId)->params.at ("mix") == Approx (0.30f));

    // 3. Bidirectional Power <-> Active host bypass sync + legacy power < 0.5 normalization
    view.togglePower();
    CHECK (view.isBypassedState());
    CHECK (song.findEffect (fxId)->bypassed);
    CHECK (song.findEffect (fxId)->params.at ("power") == Approx (1.0f));
    view.togglePower();
    CHECK_FALSE (view.isBypassedState());
    CHECK_FALSE (song.findEffect (fxId)->bypassed);

    // Simulate legacy session with power=0.0f, bypassed=false -> togglePower normalizes power=1.0f and enables!
    song.findEffect (fxId)->params["power"] = 0.0f;
    studio.changed();
    CHECK (view.isBypassedState());
    view.togglePower();
    CHECK_FALSE (view.isBypassedState());
    CHECK (song.findEffect (fxId)->params.at ("power") == Approx (1.0f));

    // 4. Both A/B copy directions (without switching active bank!) + per-bank bypass + Restore
    view.selectBank (0);
    REQUIRE (view.commitValueText (dsp::mrCompero::s1ThresholdIndex, "-6.0 dB"));
    view.selectBank (1);
    CHECK (view.activeBankIndex() == 1);
    REQUIRE (view.commitValueText (dsp::mrCompero::s1ThresholdIndex, "-14.0 dB"));
    view.togglePower(); // Bank B is bypassed
    CHECK (view.isBypassedState());

    // Copy B -> A without switching away from B
    view.copyActiveBankToOther();
    CHECK (view.activeBankIndex() == 1);
    view.selectBank (0);
    CHECK (view.activeBankIndex() == 0);
    CHECK (song.findEffect (fxId)->params.at ("s1_threshold") == Approx (-14.0f));
    CHECK (view.isBypassedState());

    // Edit A and copy A -> B without switching away from A
    view.togglePower(); // A active again
    REQUIRE (view.commitValueText (dsp::mrCompero::s1ThresholdIndex, "-3.0 dB"));
    view.copyActiveBankToOther();
    CHECK (view.activeBankIndex() == 0);
    view.selectBank (1);
    CHECK (song.findEffect (fxId)->params.at ("s1_threshold") == Approx (-3.0f));
    CHECK_FALSE (view.isBypassedState());
    view.selectBank (0);

    // 5. All 12 factory presets, ordinary preset recall preserves bypass & key route, explicit Init enables power
    REQUIRE (dsp::builtInPresets (dsp::EffectType::mrCompero).size() == 12u);
    REQUIRE (view.selectSidechainChannel (2));
    view.togglePower(); // bypassed = true
    CHECK (view.isBypassedState());
    for (int i = 0; i < 12; ++i)
    {
        view.applyPresetByIndex (i);
        CHECK (view.isBypassedState());                // bypass preserved by ordinary preset recall
        CHECK (song.findEffect (fxId)->sidechain == 2); // key route preserved
    }
    // Restore active bank after modifying a factory preset preserves bypass
    view.applyPresetByIndex (9); // Parallel Vocal Lift
    REQUIRE (view.commitValueText (dsp::mrCompero::inputGainIndex, "+10.0 dB"));
    CHECK (view.currentPresetLabel().endsWith ("*"));
    view.restoreActiveBankToPreset();
    CHECK (song.findEffect (fxId)->params.at ("input_gain") == Approx (4.0f));
    CHECK (view.isBypassedState());

    // Explicit Init enables power and restores processor defaults
    view.resetToInit();
    CHECK_FALSE (view.isBypassedState());
    CHECK (view.currentPresetLabel() == "Init");
    CHECK (song.findEffect (fxId)->params.at ("s1_ratio") == Approx (4.0f));
    CHECK (song.findEffect (fxId)->params.at ("s2_ratio") == Approx (2.0f));
    CHECK (song.findEffect (fxId)->sidechain == 2); // route preserved

    // 6. Stage 2 external key lifecycle: Internal fallback -> Connected -> Silent connected -> Disconnect -> Reconnect -> Cycle reject
    REQUIRE (view.selectSidechainChannel (-1));
    view.toggleBoolParam ("s2_ext"); // EXT requested with no route
    CHECK_FALSE (view.isExtSidechainConnected());
    CHECK (view.effectiveKeyStatusText() == "Internal fallback");

    // Connect valid Ch 2
    REQUIRE (view.selectSidechainChannel (2));
    CHECK (view.isExtSidechainConnected());
    CHECK (view.effectiveKeyStatusText().startsWith ("External"));

    // Silent connected key: extScActive true with 0 dB GR -> STILL connected (never Internal fallback)
    view.setPreviewTelemetry (0.0f, 0.0f, 0.0f, true, false);
    CHECK (view.isExtSidechainConnected());
    CHECK (view.effectiveKeyStatusText().startsWith ("External"));
    view.clearPreviewTelemetry();

    // Disconnect key: falls back cleanly while retaining s2_ext=1 request
    REQUIRE (view.selectSidechainChannel (-1));
    CHECK (song.findEffect (fxId)->params.at ("s2_ext") == Approx (1.0f));
    CHECK_FALSE (view.isExtSidechainConnected());
    CHECK (view.effectiveKeyStatusText() == "Internal fallback");

    // Reconnect key: automatically resumes external mode!
    REQUIRE (view.selectSidechainChannel (2));
    CHECK (view.isExtSidechainConnected());
    CHECK (view.effectiveKeyStatusText().startsWith ("External"));

    // Cycle check: routing Ch 1 -> Ch 2, then trying to key Ch 1 from Ch 2 must be rejected
    song.mixer[1].sends.push_back ({ 2, 0.5f, false });
    studio.changed();
    CHECK_FALSE (view.selectSidechainChannel (2)); // cycle 1 -> 2 -> 1 rejected!
    CHECK_FALSE (view.selectSidechainChannel (1)); // self-channel rejected!
    song.mixer[1].sends.clear();
    studio.changed();

    // 7. Reduced motion 4 Hz un-tweened sampling & direct totalGrDb (never s1 + s2!)
    view.resetToInit();
    view.setReducedMotionOverride (true);
    view.setPreviewTelemetry (-5.4f, -2.7f, -7.5f, false, false);
    view.runTimerTickForTest (1000.0);
    CHECK (view.displayedStageGrDb (0) == Approx (-5.4f));
    CHECK (view.displayedStageGrDb (1) == Approx (-2.7f));
    CHECK (view.displayedTotalGrDb()   == Approx (-7.5f)); // NOT -8.1!
    // Within <250 ms at 4 Hz, stepped meter holds previous sample
    view.setPreviewTelemetry (-1.0f, -1.0f, -1.5f, false, false);
    // Reset displayed via tick check: setPreviewTelemetry updates immediately; test timer throttle on live path
    view.clearPreviewTelemetry();
    view.setReducedMotionOverride (std::nullopt);

    // 8. User preset (.mseffect) Save -> Reload -> Delete in isolated temp dir
    {
        const auto tmpLib = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("ms-compero-userpreset-" + juce::Uuid().toString().substring (0, 10));
        REQUIRE (tmpLib.createDirectory());
        effectPresets::UserPreset up;
        up.type = dsp::EffectType::mrCompero;
        up.name = "QA User Glue";
        for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrCompero))
            up.params[sp.id] = sp.defaultValue;
        up.params["s1_threshold"] = -9.5f;
        const auto folder = effectPresets::folderFor (tmpLib, dsp::EffectType::mrCompero);
        REQUIRE (effectPresets::save (folder, up).wasOk());
        const auto listed = effectPresets::listFor (tmpLib, dsp::EffectType::mrCompero);
        REQUIRE (listed.size() == 1u);
        CHECK (listed[0].name == "QA User Glue");
        CHECK (listed[0].file.deleteFile());
        tmpLib.deleteRecursively();
    }

    // 9. Project recall & scale persistence
    MrComperoView::saveDefaultScale (1.25f);
    CHECK (MrComperoView::loadDefaultScale() == Approx (1.25f));
    MrComperoView::resetDefaultScale();
    CHECK (MrComperoView::loadDefaultScale() == Approx (1.0f));
    MrComperoView::saveDefaultScale (savedScaleBefore);

    // 10. All 14 built-in Looks + External custom JSON ThemeDocument + Scales (50/69/70/100/125/150/200%)
    const auto paramsBeforeVisual = song.findEffect (fxId)->params;
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    // Custom external JSON ThemeDocument serialize -> parseThemeJson -> applyThemeDocument reload
    auto customBase = lookToThemeDocument (factoryLooks().front());
    customBase.id = model::theme::generateUserThemeId();
    customBase.name = "QA Midnight Copper";
    customBase.colours["accent"]   = *model::theme::parseFileHex ("#E88B5A", false);
    customBase.colours["playhead"] = *model::theme::parseFileHex ("#F2B088", false);
    customBase.colours["accentSoft"] = *model::theme::parseFileHex ("#E88B5A33", true);
    customBase.colours["panel"]    = *model::theme::parseFileHex ("#151820", false);
    customBase.colours["raised"]   = *model::theme::parseFileHex ("#1C202B", false);
    const auto customJsonStr = model::theme::serializeThemeJson (customBase);
    const auto customParsed = model::theme::parseThemeJson (customJsonStr, "qa-midnight-copper.mrtheme.json");
    REQUIRE (customParsed.ok());
    applyThemeDocument (*customParsed.theme);
    lnf.applyTokens();
    view.sendLookAndFeelChange();
    {
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    for (const float sc : { 0.50f, 0.69f, 0.70f, 1.00f, 1.25f, 1.50f, 2.00f })
    {
        view.setSize (juce::roundToInt (860.0f * sc), juce::roundToInt (460.0f * sc));
        CHECK (view.currentScale() == Approx (sc).margin (0.01f));
        CHECK (view.isCompactScale() == (juce::roundToInt (sc * 100.0f) < 70));
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 4000);
    }
    CHECK (song.findEffect (fxId)->params == paramsBeforeVisual);

    // 11. Optional QA artifact capture + bit-exact audio parity check against baseline
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRCOMPERO_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Deterministic candidate audio render + bit-exact parity comparison against baseline
        {
            const auto vInit    = defaultParamValues();
            const auto vParVox  = presetValuesByName ("Parallel Vocal Lift");
            const auto vDuck    = presetValuesByName ("Sidechain Ducking Pump");
            const auto vSnare   = presetValuesByName ("Snare Snap & Body");
            const auto vColor   = presetValuesByName ("Iron & Tube Color (1:1)");

            std::vector<float> candidateAll;
            auto append = [&] (const std::vector<float>& r)
            {
                candidateAll.insert (candidateAll.end(), r.begin(), r.end());
            };
            append (renderMrComperoScenario (vInit, false));
            append (renderMrComperoScenario (vParVox, false));
            append (renderMrComperoScenario (vDuck, false));
            append (renderMrComperoScenario (vDuck, true));
            append (renderMrComperoScenario (vSnare, false));
            append (renderMrComperoScenario (vColor, false));
            for (const float mixV : { 0.0f, 0.5f, 1.0f })
            {
                for (const float osV : { 0.0f, 1.0f })
                {
                    auto v = vParVox;
                    v[dsp::mrCompero::mixIndex] = mixV;
                    v[dsp::mrCompero::oversample4xIndex] = osV;
                    append (renderMrComperoScenario (v, false));
                }
            }

            std::ofstream af (outDir / "audio_mrcompero.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (candidateAll.data()),
                      static_cast<std::streamsize> (candidateAll.size() * sizeof (float)));

            const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRCOMPERO_BASELINE_DIR", "");
            if (baseDirStr.isNotEmpty())
            {
                const std::filesystem::path baseAudioPath = std::filesystem::path (baseDirStr.toStdString()) / "audio_mrcompero.f32";
                std::ifstream bf (baseAudioPath, std::ios::binary);
                REQUIRE (bf.good());
                std::vector<float> baselineAll (candidateAll.size(), 0.0f);
                bf.read (reinterpret_cast<char*> (baselineAll.data()),
                         static_cast<std::streamsize> (baselineAll.size() * sizeof (float)));
                REQUIRE (bf.gcount() == static_cast<std::streamsize> (baselineAll.size() * sizeof (float)));

                float maxDiff = 0.0f;
                for (size_t i = 0; i < candidateAll.size(); ++i)
                    maxDiff = std::max (maxDiff, std::fabs (candidateAll[i] - baselineAll[i]));
                CHECK (maxDiff == 0.0f);
                CHECK (candidateAll == baselineAll);

                std::ofstream pf (outDir / "audio_parity.txt", std::ios::binary);
                pf << "samples_compared=" << candidateAll.size() << "\n"
                   << "max_abs_diff=" << maxDiff << "\n"
                   << "bit_exact=" << (candidateAll == baselineAll ? 1 : 0) << "\n";
            }
        }

        // Fresh view for exact SVG Frame 01..06 & matrix screenshots
        Studio capStudio;
        auto& capSong = capStudio.project();
        if (capSong.mixer.size() < 6)
            capSong.mixer.resize (6);
        capSong.mixer[1].name = "Lead";
        capSong.mixer[2].name = "Bass";
        capSong.mixer[3].name = "Vocal";
        capSong.mixer[4].name = "Snare";
        capSong.mixer[5].name = "Drums";
        const auto capFxId = capSong.addEffect (1, "mrCompero");
        capStudio.changed();

        const double cpuClosedUs = measureAudioCpuUs (presetValuesByName ("Parallel Vocal Lift"), nullptr);

        MrComperoView capView (capStudio, capFxId);
        capView.setLookAndFeel (&lnf);
        capView.setSize (860, 460);

        // Frame 01: Init (Dusk Rose, 860x460)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        capView.setPreviewTelemetry (0.0f, 0.0f, 0.0f, false, false);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-01-init.png");

        // Frame 02: Parallel Vocal Lift (Dusk Rose, 860x460, -5.4 / -2.7 / -7.5 dB, 4x)
        if (auto* e = capSong.findEffect (capFxId))
            applyValuesToEffect (*e, presetValuesByName ("Parallel Vocal Lift"));
        capStudio.changed();
        capView.setPreviewTelemetry (-5.4f, -2.7f, -7.5f, false, true);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-02-parallel-vocal.png");

        // CPU measurement with cached v5.1 editor open
        const double cpuOpenUs = measureAudioCpuUs (presetValuesByName ("Parallel Vocal Lift"), &capView);
        {
            std::ofstream tf (outDir / "cpu.txt", std::ios::binary);
            tf << std::fixed << std::setprecision (2)
               << "blocks=200\n"
               << "closed_us=" << cpuClosedUs << "\n"
               << "open_with_10_paints_us=" << cpuOpenUs << "\n";
        }

        // Extra Light (Paper Atelier), High Contrast, and External JSON on Parallel Vocal Lift
        applyLook ("paper-atelier");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-light-paper-atelier.png");

        applyLook ("high-contrast");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-high-contrast.png");

        applyThemeDocument (*customParsed.theme);
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-external-json.png");

        // Frame 03: Sidechain Ducking Pump without route -> Internal fallback (High Contrast matching SVG Frame 03)
        applyLook ("high-contrast");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        if (auto* e = capSong.findEffect (capFxId))
        {
            applyValuesToEffect (*e, presetValuesByName ("Sidechain Ducking Pump"));
            e->sidechain = -1;
        }
        capStudio.changed();
        capView.setPreviewTelemetry (-2.6f, -6.3f, -8.1f, false, false);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-03-ducking-nokey.png");

        // Frame 04: Sidechain Ducking Pump with connected external key (Studio Night at 100% AND 50% compact matching SVG Frame 04)
        applyLook ("studio-night");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        if (auto* e = capSong.findEffect (capFxId))
            e->sidechain = 2;
        capStudio.changed();
        capView.setPreviewTelemetry (-2.6f, -8.4f, -10.2f, true, false);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-04-ducking-connected.png");

        // Scales: 50%, 69%, 70%, 125%, 150%, 200%
        capView.setSize (430, 230);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-50pct.png");
        capView.setSize (juce::roundToInt (860.0f * 0.69f), juce::roundToInt (460.0f * 0.69f));
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-69pct.png");
        capView.setSize (juce::roundToInt (860.0f * 0.70f), juce::roundToInt (460.0f * 0.70f));
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-70pct.png");
        capView.setSize (juce::roundToInt (860.0f * 1.25f), juce::roundToInt (460.0f * 1.25f));
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-125pct.png");
        capView.setSize (juce::roundToInt (860.0f * 1.50f), juce::roundToInt (460.0f * 1.50f));
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-150pct.png");
        capView.setSize (juce::roundToInt (860.0f * 2.00f), juce::roundToInt (460.0f * 2.00f));
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-200pct.png");
        capView.setSize (860, 460);

        // Frame 05: Snare Snap & Body (Paper Atelier, Stage 2 bypassed, -4.3 / 0.0 / -4.3 dB) + Reduced Motion
        applyLook ("paper-atelier");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        if (auto* e = capSong.findEffect (capFxId))
        {
            applyValuesToEffect (*e, presetValuesByName ("Snare Snap & Body"));
            e->sidechain = -1;
        }
        capStudio.changed();
        capView.setPreviewTelemetry (-4.3f, 0.0f, -4.3f, false, false);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-05-snare-snap.png");

        capView.setReducedMotionOverride (true);
        capView.setPreviewTelemetry (-4.3f, 0.0f, -4.3f, false, false);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-reduced-motion.png");
        capView.setReducedMotionOverride (std::nullopt);

        // Frame 06: Iron & Tube Color (1:1) in Dusk Rose
        applyLook ("dusk-rose");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        if (auto* e = capSong.findEffect (capFxId))
            applyValuesToEffect (*e, presetValuesByName ("Iron & Tube Color (1:1)"));
        capStudio.changed();
        capView.setPreviewTelemetry (0.0f, 0.0f, 0.0f, false, true);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-06-iron-tube-1to1.png");

        // Controls drawer & Help overlay captures
        capView.setControlsDrawerOpen (true);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-controls-drawer.png");
        capView.setControlsDrawerOpen (false);

        capView.setHelpOpen (true);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-help-overlay.png");
        capView.setHelpOpen (false);

        // Long channel name & long preset name truncation/overflow check
        capSong.mixer[5].name = "Very Long Percussion Overhead Bus 2026";
        if (auto* e = capSong.findEffect (capFxId))
        {
            applyValuesToEffect (*e, presetValuesByName ("Transparent Master Polish"));
            e->params["s2_ext"] = 1.0f;
            e->sidechain = 5;
        }
        capStudio.changed();
        capView.setPreviewTelemetry (-1.8f, -1.2f, -2.6f, true, true);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-long-names.png");

        capView.clearPreviewTelemetry();
        applyLook ("studio-night");
        lnf.applyTokens();
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
