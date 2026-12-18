#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrDenoiseView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrDenoise.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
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

    void fillDeterministicNoise (std::vector<float>& l, std::vector<float>& r, float amp, std::uint32_t seed)
    {
        std::uint32_t rng = seed;
        for (size_t i = 0; i < l.size(); ++i)
        {
            rng = rng * 1664525u + 1013904223u;
            const float nL = (static_cast<float> (rng >> 8) / 8388608.0f - 1.0f) * amp;
            rng = rng * 1664525u + 1013904223u;
            const float nR = (static_cast<float> (rng >> 8) / 8388608.0f - 1.0f) * amp;
            l[i] = nL;
            r[i] = nR;
        }
    }

    void fillProgramPlusNoise (std::vector<float>& l, std::vector<float>& r, double sr, std::uint32_t seed)
    {
        fillDeterministicNoise (l, r, 0.045f, seed);
        for (size_t i = 0; i < l.size(); ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float env = (i >= 2048 && i < 9600) ? (0.40f + 0.15f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 3.0 * t))) : 0.0f;
            const float sigL = env * (0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t))
                                    + 0.28f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 660.0 * t))
                                    + 0.14f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1760.0 * t)));
            const float sigR = env * (0.50f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t + 0.25))
                                    + 0.25f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 520.0 * t))
                                    + 0.12f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 2100.0 * t)));
            l[i] += sigL;
            r[i] += sigR;
        }
    }

    std::vector<float> renderLegacyParitySuite (double sr = 48000.0)
    {
        auto renderCase = [sr] (bool doLearn, const std::vector<std::pair<int, float>>& overrides, bool silenceInput)
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrDenoise);
            REQUIRE (fx != nullptr);
            fx->prepare (sr, 256);
            fx->reset();

            if (doLearn)
            {
                fx->setParam (dsp::mrDenoise::learnIndex, 1.0f);
                std::vector<float> lnL (16384), lnR (16384);
                fillDeterministicNoise (lnL, lnR, 0.045f, 0x12345678u);
                for (int pos = 0; pos < 16384; pos += 256)
                    fx->process (lnL.data() + pos, lnR.data() + pos, 256, nullptr, nullptr, 120.0);
                fx->setParam (dsp::mrDenoise::learnIndex, 0.0f);
            }

            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDenoise);
            for (size_t i = 0; i < std::min<size_t> (6, specs.size()); ++i)
                fx->setParam (static_cast<int> (i), specs[i].defaultValue);
            for (const auto& [idx, val] : overrides)
                fx->setParam (idx, val);

            constexpr int frames = 12288;
            std::vector<float> l (frames, 0.0f), r (frames, 0.0f);
            if (! silenceInput)
                fillProgramPlusNoise (l, r, sr, 0x87654321u);

            for (int pos = 0; pos < frames; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, std::min (256, frames - pos), nullptr, nullptr, 120.0);

            std::vector<float> out;
            out.reserve (static_cast<size_t> (frames) * 2);
            for (int i = 0; i < frames; ++i)
            {
                out.push_back (l[static_cast<size_t> (i)]);
                out.push_back (r[static_cast<size_t> (i)]);
            }
            return out;
        };

        std::vector<float> all;
        const auto append = [&all] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderCase (false, {}, false));
        append (renderCase (true, {}, false));
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrDenoise))
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrDenoise, p);
            std::vector<std::pair<int, float>> ov;
            for (size_t i = 0; i < std::min<size_t> (6, vals.size()); ++i)
                ov.emplace_back (static_cast<int> (i), vals[i]);
            append (renderCase (true, ov, false));
        }
        append (renderCase (true, { { dsp::mrDenoise::reductionDbIndex, 16.0f }, { dsp::mrDenoise::noiseOnlyIndex, 1.0f } }, false));
        append (renderCase (true, {}, true));
        append (renderCase (false, { { dsp::mrDenoise::reductionDbIndex, 0.0f } }, false));
        return all;
    }

    dsp::mrDenoise::Telemetry measureLiveTelemetry (const std::map<std::string, float>& paramOverrides,
                                                    bool withProfile,
                                                    dsp::mrDenoise::DetectionMode detMode)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrDenoise);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);

        if (withProfile)
        {
            fx->setParam (dsp::mrDenoise::learnIndex, 1.0f);
            std::vector<float> lnL (26880), lnR (26880); // 0.56 s @ 48 kHz
            fillDeterministicNoise (lnL, lnR, 0.032f, 0x2468ace0u);
            for (size_t i = 0; i < lnL.size(); ++i)
            {
                const double t = static_cast<double> (i) / 48000.0;
                const float fan = 0.032f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 117.0 * t))
                                + 0.012f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 234.0 * t));
                lnL[i] += fan;
                lnR[i] += fan * 0.92f;
            }
            for (size_t pos = 0; pos < lnL.size(); pos += 256)
                fx->process (lnL.data() + pos, lnR.data() + pos, static_cast<int> (std::min<size_t> (256, lnL.size() - pos)), nullptr, nullptr, 120.0);
            fx->setParam (dsp::mrDenoise::learnIndex, 0.0f);
        }

        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDenoise);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        for (const auto& [k, v] : paramOverrides)
        {
            const int idx = dsp::paramIndex (dsp::EffectType::mrDenoise, k);
            if (idx >= 0)
                fx->setParam (idx, v);
        }
        dsp::mrDenoise::setDetectionMode (*fx, detMode);

        // Run program + stationary fan/hiss through actual DSP to obtain genuine measured telemetry
        std::vector<float> pL (16384), pR (16384);
        fillDeterministicNoise (pL, pR, 0.032f, 0x13579bdfu);
        for (size_t i = 0; i < pL.size(); ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float fan = 0.032f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 117.0 * t))
                            + 0.012f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 234.0 * t));
            const float vox = 0.24f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 196.0 * t))
                            + 0.14f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 392.0 * t))
                            + 0.08f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 880.0 * t))
                            + 0.05f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1800.0 * t));
            pL[i] += fan + vox;
            pR[i] += fan * 0.92f + vox * 0.95f;
        }
        for (size_t pos = 0; pos < pL.size(); pos += 256)
            fx->process (pL.data() + pos, pR.data() + pos, static_cast<int> (std::min<size_t> (256, pL.size() - pos)), nullptr, nullptr, 120.0);

        auto tel = dsp::mrDenoise::readTelemetry (*fx);
        tel.detectionMode = detMode;
        return tel;
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDenoise);
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        if (presetId.empty() || presetId == "default")
        {
            for (const auto& sp : specs)
                e->params[sp.id] = sp.defaultValue;
            e->bypassed = false;
            studio.changed();
            return;
        }
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrDenoise);
        const auto it = std::find_if (presets.begin(), presets.end(), [&] (const auto& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        const auto vals = dsp::valuesFor (dsp::EffectType::mrDenoise, *it);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        e->bypassed = false;
        studio.changed();
    }

    float paramVal (Studio& studio, model::Id fxId, const char* id)
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        if (const auto it = e->params.find (id); it != e->params.end())
            return it->second;
        for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrDenoise))
            if (std::string_view (sp.id) == id)
                return sp.defaultValue;
        FAIL ("Unknown parameter id");
        return 0.0f;
    }
}

TEST_CASE ("Mr Denoise v5.1 parameter contract, legacy presets, formatting, and UI interactions", "[ui][mrDenoise]")
{
    // 1. Verify original 6 control IDs, order, ranges, and defaults are immutable
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDenoise);
    REQUIRE (specs.size() == 34);
    CHECK (std::string (specs[0].id) == "reductionDb");
    CHECK (std::string (specs[1].id) == "sensitivity");
    CHECK (std::string (specs[2].id) == "smoothing");
    CHECK (std::string (specs[3].id) == "outputDb");
    CHECK (std::string (specs[4].id) == "learn");
    CHECK (std::string (specs[5].id) == "noiseOnly");
    CHECK (specs[0].defaultValue == Approx (12.0f));
    CHECK (specs[1].defaultValue == Approx (0.0f));
    CHECK (specs[2].defaultValue == Approx (0.45f));
    CHECK (specs[3].defaultValue == Approx (0.0f));
    CHECK (specs[4].defaultValue == Approx (0.0f));
    CHECK (specs[5].defaultValue == Approx (0.0f));

    // Verify all v5.1 additions default to neutral
    CHECK (specs[dsp::mrDenoise::inputTrimDbIndex].defaultValue == Approx (0.0f));
    CHECK (specs[dsp::mrDenoise::hissOnIndex].defaultValue == Approx (0.0f));
    CHECK (specs[dsp::mrDenoise::highCutHzIndex].defaultValue == Approx (22000.0f));
    CHECK (specs[dsp::mrDenoise::warmthIndex].defaultValue == Approx (0.0f));
    CHECK (specs[dsp::mrDenoise::colourIndex].defaultValue == Approx (0.0f));
    CHECK (specs[dsp::mrDenoise::airDbIndex].defaultValue == Approx (0.0f));
    CHECK (specs[dsp::mrDenoise::routeIndex].defaultValue == Approx (0.0f));
    CHECK (specs[dsp::mrDenoise::coreEnableIndex].defaultValue == Approx (1.0f));
    for (int j = 0; j < 18; ++j)
        CHECK (specs[static_cast<size_t> (dsp::mrDenoise::threshBias0Index + j)].defaultValue == Approx (0.0f));

    // Verify formatting helpers
    CHECK (MrDenoiseView::formatParamValue (0, 12.0) == "12.0 dB");
    CHECK (MrDenoiseView::formatParamValue (1, 1.5) == "+1.5 dB");
    CHECK (MrDenoiseView::formatParamValue (2, 0.45) == "45%");
    CHECK (MrDenoiseView::formatParamValue (8, 9000.0) == "9.0 kHz");
    CHECK (MrDenoiseView::formatParamValue (9, 22000.0) == "Off");
    CHECK (MrDenoiseView::formatParamValue (9, 12000.0) == "12.0 kHz");
    CHECK (MrDenoiseView::formatParamValue (13, 0.0) == "Stereo");
    CHECK (MrDenoiseView::formatParamValue (13, 1.0) == "Mid");
    CHECK (MrDenoiseView::formatParamValue (13, 2.0) == "Side");

    // 2. Live JUCE UI & Studio interaction tests
    juce::ScopedJuceInitialiser_GUI guiInit;
    ms::ui::StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("studio-night");
    lnf.applyTokens();

    Studio studio;
    studio.project().mixer[0].name = "Master";
    const auto fxId = studio.project().addEffect (0, "mrDenoise");
    REQUIRE (fxId != model::invalidId);

    MrDenoiseView view (studio, fxId);
    view.setSize (960, 508);
    view.resized();

    CHECK (view.controlsDrawerParamCount() == 34);
    CHECK_FALSE (view.isDetailMode());
    CHECK_FALSE (view.isLinearAxis());
    CHECK_FALSE (view.isHoldActive());
    CHECK_FALSE (view.isHelpOpen());

    // Linked Denoising slider gesture + Undo/Redo
    view.beginStrengthDrag();
    view.updateStrengthDrag (18.5f);
    view.endStrengthDrag();
    CHECK (paramVal (studio, fxId, "reductionDb") == Approx (18.5f));
    studio.undo();
    CHECK (paramVal (studio, fxId, "reductionDb") == Approx (12.0f));
    studio.redo();
    CHECK (paramVal (studio, fxId, "reductionDb") == Approx (18.5f));

    // Detail mode, 9-point Threshold vs Reduction bias editing, and selective curve Reset
    view.setDetailMode (true);
    CHECK (view.isDetailMode());
    view.setBiasCurveMode (0);
    view.beginBiasDrag (4); // 1 kHz threshold bias
    view.updateBiasDrag (4, 4.5f);
    view.endBiasDrag();
    CHECK (paramVal (studio, fxId, "bias4") == Approx (4.5f));

    view.setBiasCurveMode (1);
    view.beginBiasDrag (4); // 1 kHz reduction bias
    view.updateBiasDrag (4, -3.5f);
    view.endBiasDrag();
    CHECK (paramVal (studio, fxId, "bias13") == Approx (-3.5f));

    // Resetting Reduction bias leaves Threshold bias intact
    view.resetSelectedBiasCurve();
    CHECK (paramVal (studio, fxId, "bias13") == Approx (0.0f));
    CHECK (paramVal (studio, fxId, "bias4") == Approx (4.5f));

    // Direct numeric text commit (including "off" for High cut and "kHz" parsing)
    CHECK (view.commitValueText (dsp::mrDenoise::highCutHzIndex, "8.5 kHz"));
    CHECK (paramVal (studio, fxId, "top") == Approx (8500.0f));
    CHECK (view.commitValueText (dsp::mrDenoise::highCutHzIndex, "Off"));
    CHECK (paramVal (studio, fxId, "top") == Approx (22000.0f));
    CHECK (view.commitValueText (dsp::mrDenoise::smoothingIndex, "65%"));
    CHECK (paramVal (studio, fxId, "smoothing") == Approx (0.65f));

    // Stereo / Mid / Side routing & Mono bus protection
    view.cycleRoutingMode();
    CHECK (paramVal (studio, fxId, "route") == Approx (1.0f));
    view.cycleRoutingMode();
    CHECK (paramVal (studio, fxId, "route") == Approx (2.0f));
    view.setMonoBusForTest (true);
    CHECK (paramVal (studio, fxId, "route") == Approx (0.0f));
    view.cycleRoutingMode();
    CHECK (paramVal (studio, fxId, "route") == Approx (0.0f));
    view.setMonoBusForTest (false);

    // Non-modal Help overlay & Curve Editor overlay (zero OS DialogWindow)
    view.setHelpOpen (true);
    CHECK (view.isHelpOpen());
    auto helpImg = view.createComponentSnapshot (view.getLocalBounds(), false);
    CHECK (countNonUniformPixels (helpImg) > 5000);
    view.setHelpOpen (false);
    CHECK_FALSE (view.isHelpOpen());

    view.setCurveEditorOpen (true);
    CHECK (view.isCurveEditorOpen());
    view.setCurveEditorOpen (false);
    CHECK_FALSE (view.isCurveEditorOpen());

    // A/B bank snapshot & directional copy
    view.selectBank (0);
    view.setParamSingleCheckpoint (dsp::mrDenoise::airDbIndex, 3.0f);
    view.selectBank (1);
    view.setParamSingleCheckpoint (dsp::mrDenoise::airDbIndex, -2.0f);
    view.selectBank (0);
    CHECK (paramVal (studio, fxId, "air") == Approx (3.0f));
    view.copyActiveBankToOther();
    view.selectBank (1);
    CHECK (paramVal (studio, fxId, "air") == Approx (3.0f));

    // All 14 factory Looks + High Contrast + custom JSON Look redraw cleanly
    for (const auto& look : factoryLooks())
    {
        applyLook (look.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (snap) > 5000);
    }

    // Hidden view suspends timer cleanly (0% idle background paint)
    view.setVisible (false);
    CHECK_FALSE (view.isTimerRunningForTest());
    view.setVisible (true);
    CHECK (view.isTimerRunningForTest());

    // Project JSON save/reload resets noiseOnly & learn OFF while preserving curves & profile
    view.toggleNoiseOnly();
    CHECK (paramVal (studio, fxId, "noiseOnly") == Approx (1.0f));
    const auto savedJson = app::projectToJson (studio.project());
    model::Project reloaded;
    REQUIRE (app::projectFromJson (savedJson, reloaded).ok());
    REQUIRE_FALSE (reloaded.mixer[0].effects.empty());
    const auto& reFx = reloaded.mixer[0].effects.back();
    CHECK (reFx.type == "mrDenoise");
    CHECK (reFx.params.at ("noiseOnly") == Approx (0.0f));
    CHECK (reFx.params.at ("learn") == Approx (0.0f));
    CHECK (reFx.params.at ("bias4") == Approx (4.5f));

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Mr Denoise v5.1 legacy render parity, 6-state visual QA captures, and CPU metrics", "[ui][mrDenoise][qa]")
{
    const auto currentAudio = renderLegacyParitySuite (48000.0);
    REQUIRE (! currentAudio.empty());
    for (float v : currentAudio)
        REQUIRE (std::isfinite (v));

    float measuredParityMaxDiff = -1.0f;
    const char* capEnv = std::getenv ("MS_MRDENOISE_CAPTURE_DIR");
    if (capEnv == nullptr || *capEnv == '\0')
        return;

    const std::filesystem::path qaRoot (capEnv);
    const std::filesystem::path baseAudioPath = qaRoot / "baseline" / "audio_before.f32";
    if (std::filesystem::exists (baseAudioPath))
    {
        std::ifstream in (baseAudioPath, std::ios::binary);
        REQUIRE (in.good());
        std::vector<float> baseline (currentAudio.size(), 0.0f);
        in.read (reinterpret_cast<char*> (baseline.data()),
                 static_cast<std::streamsize> (baseline.size() * sizeof (float)));
        REQUIRE (in.gcount() == static_cast<std::streamsize> (baseline.size() * sizeof (float)));

        measuredParityMaxDiff = 0.0f;
        for (size_t i = 0; i < currentAudio.size(); ++i)
            measuredParityMaxDiff = std::max (measuredParityMaxDiff, std::abs (currentAudio[i] - baseline[i]));
        INFO ("Legacy parity maxDiff = " << measuredParityMaxDiff);
        CHECK (measuredParityMaxDiff == 0.0f);
    }

    const std::filesystem::path outDir = qaRoot / "actual";
    std::filesystem::create_directories (outDir);

    juce::ScopedJuceInitialiser_GUI guiInit;
    ms::ui::StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    Studio capStudio;
    capStudio.project().mixer[0].name = "Master";
    const auto fxId = capStudio.project().addEffect (0, "mrDenoise");
    REQUIRE (fxId != model::invalidId);

    MrDenoiseView view (capStudio, fxId);
    view.setReducedMotionOverride (true);
    view.setSize (960, 508);
    view.resized();

    auto snapTo = [&] (const std::string& filename)
    {
        const auto img = view.createComponentSnapshot (view.getLocalBounds(), false);
        savePng (img, outDir / filename);
    };

    // Frame 1: Studio Night, Quick, Default, Frozen profile, Log
    applyLook ("studio-night");
    lnf.applyTokens();
    view.lookAndFeelChanged();
    applyPresetToEffect (capStudio, fxId, "default");
    view.setDetailMode (false);
    view.setLinearAxis (false);
    view.setHoldActive (false);
    view.injectTelemetryForTest (measureLiveTelemetry ({}, true, dsp::mrDenoise::DetectionMode::freeze));
    snapTo ("frame_1_quick_default_studio_night.png");

    // Frame 2: Moss & Signal, Quick, Steady Fan / AC, Auto profile
    applyLook ("moss-signal");
    lnf.applyTokens();
    view.lookAndFeelChanged();
    applyPresetToEffect (capStudio, fxId, "mrDenoiseSteadyFan");
    view.setDetailMode (false);
    view.setLinearAxis (false);
    view.injectTelemetryForTest (measureLiveTelemetry (
        { { "reductionDb", 14.0f }, { "sensitivity", 1.5f }, { "smoothing", 0.60f } },
        true, dsp::mrDenoise::DetectionMode::autoDetect));
    snapTo ("frame_2_quick_steady_fan_moss.png");

    // Frame 3: Studio Night, Detail, Heavy Amp / Tape Hiss, Threshold bias curve, De-hiss on
    applyLook ("studio-night");
    lnf.applyTokens();
    view.lookAndFeelChanged();
    applyPresetToEffect (capStudio, fxId, "mrDenoiseHeavyHiss");
    if (auto* e = capStudio.project().findEffect (fxId))
    {
        e->params["hissOn"] = 1.0f;
        e->params["hiss"] = 5.0f;
        e->params["cut"] = 9000.0f;
        e->params["warm"] = 27.0f;
        e->params["air"] = 1.5f;
        e->params["bias0"] = -2.0f;
        e->params["bias1"] = -1.5f;
        e->params["bias2"] = 0.0f;
        e->params["bias3"] = -0.5f;
        e->params["bias4"] = 2.0f;
        e->params["bias5"] = 2.5f;
        e->params["bias6"] = 5.0f;
        e->params["bias7"] = 4.0f;
        e->params["bias8"] = 2.5f;
    }
    capStudio.changed();
    view.setDetailMode (true);
    view.setBiasCurveMode (0);
    view.setLinearAxis (false);
    view.injectTelemetryForTest (measureLiveTelemetry (
        { { "reductionDb", 18.0f }, { "sensitivity", 2.5f }, { "smoothing", 0.70f }, { "hissOn", 1.0f }, { "hiss", 5.0f }, { "warm", 27.0f }, { "air", 1.5f } },
        true, dsp::mrDenoise::DetectionMode::freeze));
    snapTo ("frame_3_detail_heavy_hiss_studio_night.png");

    // Frame 4: Porcelain (light Look), Detail, Gentle Dialogue, Reduction bias curve
    applyLook ("porcelain");
    lnf.applyTokens();
    view.lookAndFeelChanged();
    applyPresetToEffect (capStudio, fxId, "mrDenoiseGentleDialogue");
    if (auto* e = capStudio.project().findEffect (fxId))
    {
        e->params["warm"] = 15.0f;
        e->params["bias9"] = -3.0f;
        e->params["bias10"] = -3.0f;
        e->params["bias11"] = -1.5f;
        e->params["bias12"] = -0.5f;
        e->params["bias13"] = 0.0f;
        e->params["bias14"] = 2.0f;
        e->params["bias15"] = 4.5f;
        e->params["bias16"] = 3.0f;
        e->params["bias17"] = 0.5f;
    }
    capStudio.changed();
    view.setDetailMode (true);
    view.setBiasCurveMode (1);
    view.setLinearAxis (false);
    view.injectTelemetryForTest (measureLiveTelemetry (
        { { "reductionDb", 10.0f }, { "sensitivity", -1.0f }, { "smoothing", 0.40f }, { "warm", 15.0f } },
        true, dsp::mrDenoise::DetectionMode::freeze));
    snapTo ("frame_4_detail_gentle_porcelain.png");

    // Frame 5: High Contrast, Quick, Light Room Hiss, Profile empty
    applyLook ("high-contrast");
    lnf.applyTokens();
    view.lookAndFeelChanged();
    applyPresetToEffect (capStudio, fxId, "mrDenoiseLightHiss");
    view.setDetailMode (false);
    view.setLinearAxis (false);
    view.injectTelemetryForTest (measureLiveTelemetry (
        { { "reductionDb", 8.0f }, { "sensitivity", 0.0f }, { "smoothing", 0.50f } },
        false, dsp::mrDenoise::DetectionMode::manual));
    snapTo ("frame_5_quick_empty_high_contrast.png");

    // Frame 6: Ember, Detail, Linear axis, Noise only active, De-hiss on
    applyLook ("ember");
    lnf.applyTokens();
    view.lookAndFeelChanged();
    applyPresetToEffect (capStudio, fxId, "default");
    if (auto* e = capStudio.project().findEffect (fxId))
    {
        e->params["noiseOnly"] = 1.0f;
        e->params["hissOn"] = 1.0f;
        e->params["hiss"] = 9.0f;
        e->params["cut"] = 8200.0f;
    }
    capStudio.changed();
    view.setDetailMode (true);
    view.setBiasCurveMode (0);
    view.setLinearAxis (true);
    view.injectTelemetryForTest (measureLiveTelemetry (
        { { "reductionDb", 12.0f }, { "noiseOnly", 1.0f }, { "hissOn", 1.0f }, { "hiss", 9.0f }, { "cut", 8200.0f } },
        true, dsp::mrDenoise::DetectionMode::freeze));
    snapTo ("frame_6_detail_noise_only_lin_ember.png");

    // Extra QA captures: Zoom 50%, 150%, Help overlay, Curve Edit overlay, Controls Drawer
    applyLook ("studio-night");
    lnf.applyTokens();
    view.lookAndFeelChanged();
    applyPresetToEffect (capStudio, fxId, "default");
    view.setDetailMode (false);
    view.setLinearAxis (false);
    view.injectTelemetryForTest (measureLiveTelemetry ({}, true, dsp::mrDenoise::DetectionMode::freeze));

    view.setSize (480, 254);
    view.resized();
    snapTo ("scale_50_studio_night.png");

    view.setSize (1440, 762);
    view.resized();
    snapTo ("scale_150_studio_night.png");

    view.setSize (960, 508);
    view.resized();
    view.setHelpOpen (true);
    snapTo ("help_overlay.png");
    view.setHelpOpen (false);

    view.setDetailMode (true);
    view.setCurveEditorOpen (true);
    snapTo ("curve_edit_overlay.png");
    view.setCurveEditorOpen (false);

    view.setControlsDrawerOpen (true);
    snapTo ("controls_drawer.png");
    view.setControlsDrawerOpen (false);

    // AFTER CPU measurements (100 full paints at 960x508 + 10s DSP stereo @ 48 kHz)
    view.setDetailMode (false);
    juce::Image scratch (juce::Image::ARGB, 960, 508, true);
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i)
    {
        juce::Graphics g (scratch);
        view.paintEntireComponent (g, false);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double paintMs = std::chrono::duration<double, std::milli> (t1 - t0).count();

    auto fx = dsp::createEffect (dsp::EffectType::mrDenoise);
    fx->prepare (48000.0, 256);
    fx->setParam (dsp::mrDenoise::learnIndex, 1.0f);
    std::vector<float> lnL (16384), lnR (16384);
    fillDeterministicNoise (lnL, lnR, 0.045f, 42u);
    for (int pos = 0; pos < 16384; pos += 256)
        fx->process (lnL.data() + pos, lnR.data() + pos, 256, nullptr, nullptr, 120.0);
    fx->setParam (dsp::mrDenoise::learnIndex, 0.0f);

    std::vector<float> bufL (480000), bufR (480000);
    fillProgramPlusNoise (bufL, bufR, 48000.0, 99u);
    const auto d0 = std::chrono::steady_clock::now();
    for (int pos = 0; pos < 480000; pos += 256)
        fx->process (bufL.data() + pos, bufR.data() + pos, 256, nullptr, nullptr, 120.0);
    const auto d1 = std::chrono::steady_clock::now();
    const double dspMs = std::chrono::duration<double, std::milli> (d1 - d0).count();

    std::ofstream mf (outDir / "cpu_after.txt", std::ios::trunc);
    mf << std::fixed << std::setprecision (3)
       << "after_paint_100_total_ms=" << paintMs << "\n"
       << "after_paint_avg_ms=" << (paintMs / 100.0) << "\n"
       << "after_dsp_10s_total_ms=" << dspMs << "\n"
       << "after_dsp_rt_pct=" << (dspMs / 100.0) << "\n"
       << "audio_parity_max_diff=" << std::setprecision (9) << measuredParityMaxDiff << "\n";

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
