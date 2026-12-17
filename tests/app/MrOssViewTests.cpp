#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/Widgets.h>
#include <views/EffectEditor.h>
#include <views/MrOssView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrOss.h>
#include <ms/model/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <numbers>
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

    float paramOrDef (Studio& studio, model::Id fxId, const char* id)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
        float def = 0.0f;
        for (const auto& sp : specs)
            if (std::string (sp.id) == id)
                def = sp.defaultValue;
        if (const auto* e = studio.project().findEffect (fxId))
            if (const auto it = e->params.find (id); it != e->params.end())
                return it->second;
        return def;
    }

    std::vector<float> renderMrOssScenario (const std::vector<float>& params,
                                            bool provideExtSc,
                                            double sr = 48000.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrOss);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (total), r (total), scL (total), scR (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const int hit = i % 1600;
            const float env = hit < 280 ? 0.85f * std::exp (-static_cast<float> (hit) / 120.0f) : 0.16f;
            const float s1 = env * static_cast<float> (std::sin (2.0 * std::numbers::pi * 110.0 * t));
            const float s2 = 0.28f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 6400.0 * t));
            const float s3 = 0.22f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 2400.0 * t));
            l[static_cast<size_t> (i)] = s1 + s2 + s3;
            r[static_cast<size_t> (i)] = s1 * 0.92f + s2 * 1.05f - s3;
            const float kick = hit < 240 ? 0.95f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 60.0 * t)) : 0.0f;
            scL[static_cast<size_t> (i)] = kick;
            scR[static_cast<size_t> (i)] = kick;
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk,
                         provideExtSc ? scL.data() + pos : nullptr,
                         provideExtSc ? scR.data() + pos : nullptr,
                         120.0);
        }

        const auto tel = dsp::mrOss::readTelemetry (*fx);
        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 4));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (tel.gainReductionDb);
        out.push_back (tel.hfReductionDb);
        out.push_back (static_cast<float> (fx->latencySamples()));
        out.push_back (tel.extScActive ? 1.0f : 0.0f);
        return out;
    }

    dsp::mrOss::Telemetry measureRealTelemetry (const std::vector<float>& params,
                                                double freqHz,
                                                float amp,
                                                bool provideExtSc = false,
                                                double sr = 48000.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrOss);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (total), r (total), scL (total, 0.0f), scR (total, 0.0f);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            l[static_cast<size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * std::numbers::pi * freqHz * t));
            r[static_cast<size_t> (i)] = amp * static_cast<float> (std::cos (2.0 * std::numbers::pi * freqHz * t));
            if (provideExtSc)
                scL[static_cast<size_t> (i)] = scR[static_cast<size_t> (i)] = 0.6f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 80.0 * t));
        }
        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk,
                         provideExtSc ? scL.data() + pos : nullptr,
                         provideExtSc ? scR.data() + pos : nullptr,
                         120.0);
        }
        return dsp::mrOss::readTelemetry (*fx);
    }

    std::vector<float> presetValuesByName (const std::string& name)
    {
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrOss))
            if (p.name == name)
                return dsp::valuesFor (dsp::EffectType::mrOss, p);
        return {};
    }
}

TEST_CASE ("Mr OSS 14-parameter contract, 21 factory presets, latencies, VU knots and deterministic audio", "[ui][mrOss]")
{
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrOss);
    REQUIRE (specs.size() == 14u);
    CHECK (std::string (specs[0].id)  == "input_db");
    CHECK (std::string (specs[1].id)  == "output_db");
    CHECK (std::string (specs[2].id)  == "ratio");
    CHECK (std::string (specs[3].id)  == "attack_ms");
    CHECK (std::string (specs[4].id)  == "release_ms");
    CHECK (std::string (specs[5].id)  == "mix_pct");
    CHECK (std::string (specs[6].id)  == "sc_hpf_hz");
    CHECK (std::string (specs[7].id)  == "sc_mid_freq_hz");
    CHECK (std::string (specs[8].id)  == "sc_mid_gain_db");
    CHECK (std::string (specs[9].id)  == "sc_hf_db");
    CHECK (std::string (specs[10].id) == "ext_sc");
    CHECK (std::string (specs[11].id) == "interstage");
    CHECK (std::string (specs[12].id) == "power");
    CHECK (std::string (specs[13].id) == "oversample_4x");

    // VU non-linear calibration knots
    CHECK (MrOssView::vuNormForGrDb (-20.0f) == Approx (0.00f));
    CHECK (MrOssView::vuNormForGrDb (-10.0f) == Approx (0.25f));
    CHECK (MrOssView::vuNormForGrDb ( -7.0f) == Approx (0.39f));
    CHECK (MrOssView::vuNormForGrDb ( -5.0f) == Approx (0.52f));
    CHECK (MrOssView::vuNormForGrDb ( -3.0f) == Approx (0.67f));
    CHECK (MrOssView::vuNormForGrDb ( -2.0f) == Approx (0.78f));
    CHECK (MrOssView::vuNormForGrDb ( -1.0f) == Approx (0.89f));
    CHECK (MrOssView::vuNormForGrDb (  0.0f) == Approx (1.00f));

    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrOss);
    REQUIRE (presets.size() == 21u);
    CHECK (presets[0].name == "00 - Init (Default)");

    const auto kickVals  = presetValuesByName ("Kick Drum - Thump & Beater Snap");
    const auto vocalVals = presetValuesByName ("Vocal - HF De-Esser & Harshness Tamer");
    const auto bassVals  = presetValuesByName ("Bass - External Kick Sidechain Duck");
    REQUIRE (kickVals.size() == 14u);
    REQUIRE (vocalVals.size() == 14u);
    REQUIRE (bassVals.size() == 14u);

    // Latencies: 0 samples at 1x, 16 samples at 4x
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrOss);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        CHECK (fx->latencySamples() == 0);
        fx->setParam (dsp::mrOss::oversample4xIndex, 1.0f);
        CHECK (fx->latencySamples() == 16);
        fx->setParam (dsp::mrOss::oversample4xIndex, 0.0f);
        CHECK (fx->latencySamples() == 0);
    }

    // Disconnected EXT-SC fails safely to 0 dB GR
    {
        const auto res = renderMrOssScenario (bassVals, false);
        CHECK (std::fabs (res[res.size() - 4]) < 1.0e-4f);
        CHECK (res[res.size() - 1] == Approx (0.0f));
    }
    // Connected EXT-SC ducks cleanly
    {
        const auto res = renderMrOssScenario (bassVals, true);
        CHECK (res[res.size() - 4] < -0.5f);
        CHECK (res[res.size() - 1] == Approx (1.0f));
    }

    if (const char* dirEnv = std::getenv ("MS_MROSS_DUMP_DIR"); dirEnv != nullptr && *dirEnv != '\0')
    {
        const std::filesystem::path outDir (dirEnv);
        std::filesystem::create_directories (outDir);

        {
            std::ofstream cf (outDir / "contract.txt");
            cf << "effect=" << dsp::toString (dsp::EffectType::mrOss) << "\n";
            cf << "paramCount=" << specs.size() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << ":" << specs[i].id << "|" << specs[i].name
                   << "|min=" << specs[i].min << "|max=" << specs[i].max
                   << "|def=" << specs[i].defaultValue
                   << "|log=" << (specs[i].logarithmic ? 1 : 0)
                   << "|toggle=" << (specs[i].toggle ? 1 : 0)
                   << "|choices=" << (specs[i].choices ? specs[i].choices : "") << "\n";
            }
            cf << "presetCount=" << presets.size() << "\n";
            for (const auto& p : presets)
                cf << "preset:" << p.group << "|" << p.name << "\n";
        }

        {
            std::ofstream af (outDir / "audio_mross.f32", std::ios::binary);
            const auto initVals = dsp::valuesFor (dsp::EffectType::mrOss, presets[0]);
            auto kickMix0 = kickVals;  kickMix0[dsp::mrOss::mixPctIndex] = 0.0f;
            auto kickMix50 = kickVals; kickMix50[dsp::mrOss::mixPctIndex] = 0.5f;
            auto interOut = initVals;  interOut[dsp::mrOss::interstageIndex] = 0.0f;

            const std::vector<std::pair<std::vector<float>, bool>> scenarios {
                { initVals, false },
                { kickVals, false },
                { kickMix0, false },
                { kickMix50, false },
                { vocalVals, false },
                { bassVals, false },
                { bassVals, true },
                { interOut, false }
            };
            for (const auto& [pv, ext] : scenarios)
            {
                const auto data = renderMrOssScenario (pv, ext);
                af.write (reinterpret_cast<const char*> (data.data()),
                          static_cast<std::streamsize> (data.size() * sizeof (float)));
            }
        }
    }
}

TEST_CASE ("Mr OSS v5.1 native UI controls, A/B, bypass sync, sidechain routing, Looks, scaling and captures", "[ui][mrOss]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const float savedScaleBefore = MrOssView::loadDefaultScale();

    StudioLookAndFeel lnf;
    applyLook ("dusk-rose");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 4)
        song.mixer.resize (4);
    song.mixer[1].name = "Kick";
    song.mixer[2].name = "Bass";
    song.mixer[3].name = "Vocal";
    const auto fxId = song.addEffect (1, "mrOss");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrOssView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.sendLookAndFeelChange();
    view.setSize (MrOssView::baseWidth, MrOssView::baseHeight);

    // Controls drawer has all 14 parameters; no placeholder Help guide in this checkout
    CHECK (view.controlsDrawerParamCount() == 14);
    CHECK_FALSE (view.isControlsDrawerOpen());
    CHECK_FALSE (view.hasSupportedHelpGuide());
    CHECK (view.displayedLatencySamples() == 0);
    CHECK_FALSE (view.isDeleteUserPresetEnabled());
    CHECK (view.currentPresetDisplayText() == "00 - Init (Default)");
    CHECK (view.detectorStatusText() == "Internal detector");
    CHECK (view.meterReadoutText() == "0.0 dB GR");

    // Capture 01: Native 840x430 Dusk Rose Init (target: frame 01)
    const auto img01 = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
    CHECK (img01.getWidth() == 840);
    CHECK (img01.getHeight() == 430);
    CHECK (countNonUniformPixels (img01) > 50000);

    // Numeric entry, clamping, invalid rejection, dirty marker and Undo
    CHECK (view.commitNumericValueText ("input_db", "28.0 dB"));
    CHECK (paramOrDef (studio, fxId, "input_db") == Approx (28.0f));
    CHECK (view.currentPresetDisplayText().endsWith (" *"));
    CHECK (view.commitNumericValueText ("sc_hpf_hz", "Off"));
    CHECK (paramOrDef (studio, fxId, "sc_hpf_hz") == Approx (20.0f));
    CHECK (view.commitNumericValueText ("sc_hf_db", "Flat"));
    CHECK (paramOrDef (studio, fxId, "sc_hf_db") == Approx (0.0f));
    CHECK (view.commitNumericValueText ("mix_pct", "35%"));
    CHECK (paramOrDef (studio, fxId, "mix_pct") == Approx (0.35f));
    CHECK (view.commitNumericValueText ("ratio", "12:1"));
    CHECK (paramOrDef (studio, fxId, "ratio") == Approx (3.0f));
    CHECK_FALSE (view.commitNumericValueText ("attack_ms", "not-a-number"));
    CHECK (paramOrDef (studio, fxId, "attack_ms") == Approx (0.6f));
    studio.undo();
    CHECK (paramOrDef (studio, fxId, "ratio") == Approx (1.0f));

    // A/B compare, directional copy & Restore preserving outer bypass
    view.selectBank (1);
    CHECK (view.activeBankIndex() == 1);
    CHECK (view.applyFactoryPresetByName ("Kick Drum - Thump & Beater Snap"));
    CHECK (view.displayedLatencySamples() == 16);
    CHECK (paramOrDef (studio, fxId, "oversample_4x") == Approx (1.0f));
    view.selectBank (0);
    CHECK (view.activeBankIndex() == 0);
    CHECK (paramOrDef (studio, fxId, "input_db") == Approx (28.0f));
    view.copyActiveBankToOther();
    view.selectBank (1);
    CHECK (paramOrDef (studio, fxId, "input_db") == Approx (28.0f));
    view.selectBank (0);

    // Power / Header Active / Host Bypass sync & preset recall skipping power
    view.triggerPowerToggle();
    CHECK (view.isEffectivelyBypassed());
    CHECK (view.meterReadoutText() == "Bypassed");
    CHECK (studio.project().findEffect (fxId)->bypassed);
    CHECK (paramOrDef (studio, fxId, "power") == Approx (1.0f));

    // Ordinary preset load preserves bypass (and clears transient copy toast)
    CHECK (view.applyFactoryPresetByName ("Kick Drum - Thump & Beater Snap"));
    CHECK (view.isEffectivelyBypassed());
    const auto imgBypassed = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);

    // Explicit Init re-enables processing and restores defaults
    view.triggerInit();
    CHECK_FALSE (view.isEffectivelyBypassed());
    CHECK (paramOrDef (studio, fxId, "input_db") == Approx (18.0f));
    CHECK (view.displayedLatencySamples() == 0);

    // Oversampling toggle + Interstage toggle
    view.triggerOversampleToggle();
    CHECK (view.displayedLatencySamples() == 16);
    view.triggerOversampleToggle();
    CHECK (view.displayedLatencySamples() == 0);
    view.triggerInterstageToggle();
    CHECK (paramOrDef (studio, fxId, "interstage") == Approx (0.0f));
    view.triggerInterstageToggle();
    CHECK (paramOrDef (studio, fxId, "interstage") == Approx (1.0f));

    // Capture 02: Kick Drum - Thump & Beater Snap (4x OS) with REAL processed DSP telemetry
    REQUIRE (view.applyFactoryPresetByName ("Kick Drum - Thump & Beater Snap"));
    {
        const auto kickVals = presetValuesByName ("Kick Drum - Thump & Beater Snap");
        const auto tel = measureRealTelemetry (kickVals, 120.0, 0.34f, false);
        CHECK (tel.gainReductionDb < -1.0f);
        view.applyObservedTelemetry (tel, true);
    }
    const auto img02 = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);

    // Capture 03: Vocal - HF De-Esser & Harshness Tamer with REAL processed DSP GR + HF attenuation
    REQUIRE (view.applyFactoryPresetByName ("Vocal - HF De-Esser & Harshness Tamer"));
    {
        const auto vocalVals = presetValuesByName ("Vocal - HF De-Esser & Harshness Tamer");
        const auto tel = measureRealTelemetry (vocalVals, 6800.0, 0.42f, false);
        CHECK (tel.gainReductionDb < -1.0f);
        CHECK (tel.hfReductionDb < -0.5f);
        view.applyObservedTelemetry (tel, true);
        CHECK (view.meterReadoutText().contains ("HF"));
    }
    const auto img03 = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);

    // Capture Controls Drawer open
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    const auto imgDrawer = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
    view.setControlsDrawerOpen (false);

    // Capture 04: High Contrast + Bass - External Kick Sidechain Duck with NO routed key -> "No key - 0 dB GR"
    applyLook ("high-contrast");
    lnf.applyTokens();
    view.sendLookAndFeelChange();
    REQUIRE (view.applyFactoryPresetByName ("Bass - External Kick Sidechain Duck"));
    {
        const auto bassVals = presetValuesByName ("Bass - External Kick Sidechain Duck");
        const auto tel = measureRealTelemetry (bassVals, 80.0, 0.5f, false);
        CHECK (std::fabs (tel.gainReductionDb) < 1.0e-4f);
        view.applyObservedTelemetry (tel, true);
    }
    CHECK (view.detectorStatusText().startsWith ("No key"));
    const auto img04 = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);

    // Valid connected sidechain channel (even while silent!) shows External - Ch 2, NOT "No key"
    if (auto* e = studio.project().findEffect (fxId))
        e->sidechain = 2;
    studio.changed();
    CHECK (view.detectorStatusText().startsWith ("External"));
    if (auto* e = studio.project().findEffect (fxId))
        e->sidechain = -1;
    studio.changed();

    // Light Look (Paper Atelier)
    applyLook ("paper-atelier");
    lnf.applyTokens();
    view.sendLookAndFeelChange();
    REQUIRE (view.applyFactoryPresetByName ("00 - Init (Default)"));
    view.applyObservedTelemetry (dsp::mrOss::Telemetry {}, true);
    const auto imgLight = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);

    // External JSON ThemeDocument reload
    {
        auto doc = lookToThemeDocument (currentLook());
        doc.id = "custom-oss-qa";
        doc.name = "Custom OSS QA";
        applyThemeDocument (doc);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        CHECK (currentLook().id == "custom-oss-qa");
    }

    // All 6 scales (50%, 75%, 100%, 125%, 150%, 200%) + default scale persistence
    applyLook ("dusk-rose");
    lnf.applyTokens();
    view.sendLookAndFeelChange();
    juce::Image img50, img200;
    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        const int w = juce::roundToInt (static_cast<float> (MrOssView::baseWidth) * sc);
        const int h = juce::roundToInt (static_cast<float> (MrOssView::baseHeight) * sc);
        view.setSize (w, h);
        CHECK (view.currentScale() == Approx (sc).margin (0.01f));
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), true, 1.0f);
        CHECK (countNonUniformPixels (snap) > 10000);
        if (sc == 0.5f)  img50 = snap;
        if (sc == 2.0f)  img200 = snap;
    }

    MrOssView::saveDefaultScale (1.25f);
    CHECK (MrOssView::loadDefaultScale() == Approx (1.25f));
    MrOssView::saveDefaultScale (savedScaleBefore);

    if (const char* dirEnv = std::getenv ("MS_MROSS_DUMP_DIR"); dirEnv != nullptr && *dirEnv != '\0')
    {
        const std::filesystem::path outDir (dirEnv);
        savePng (img01,       outDir / "actual-01-init.png");
        savePng (img02,       outDir / "actual-02-kick-4x.png");
        savePng (img03,       outDir / "actual-03-vocal-hf.png");
        savePng (img04,       outDir / "actual-04-bass-nokey.png");
        savePng (imgLight,    outDir / "extra-paper-atelier.png");
        savePng (img50,       outDir / "extra-50pct.png");
        savePng (img200,      outDir / "extra-200pct.png");
        savePng (imgBypassed, outDir / "extra-bypassed.png");
        savePng (imgDrawer,   outDir / "extra-controls-drawer.png");
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
