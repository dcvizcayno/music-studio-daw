#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/MrMuCompView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrMuComp.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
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
    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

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

    struct RenderCase
    {
        std::string label;
        std::array<float, 8> params;
        bool provideExternalKey = false;
        bool bypass = false;
    };

    std::vector<float> renderMuCompCase (const RenderCase& rc)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrMuComp);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < 8; ++i)
            fx->setParam (i, rc.params[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800; // 100 ms @ 48 kHz
        std::vector<float> l (total), r (total), scL (total), scR (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 1200 < 500) ? 0.85f : 0.14f;
            l[static_cast<size_t> (i)] = env * (0.52f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 75.0 * t))
                                              + 0.38f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 840.0 * t)));
            r[static_cast<size_t> (i)] = env * (0.48f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 92.0 * t))
                                              + 0.34f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1260.0 * t)));
            const float kEnv = (i % 1000 < 300) ? 0.90f : 0.05f;
            scL[static_cast<size_t> (i)] = kEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * 60.0 * t));
            scR[static_cast<size_t> (i)] = kEnv * static_cast<float> (std::cos (2.0 * std::numbers::pi * 60.0 * t));
        }

        if (! rc.bypass)
        {
            for (int pos = 0; pos < total; pos += 256)
            {
                const int chunk = std::min (256, total - pos);
                fx->process (l.data() + pos, r.data() + pos, chunk,
                             rc.provideExternalKey ? scL.data() + pos : nullptr,
                             rc.provideExternalKey ? scR.data() + pos : nullptr,
                             120.0);
            }
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 1));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (rc.bypass ? 0.0f : fx->gainReductionDb());
        return out;
    }

    std::vector<float> renderAllMuCompParityCases()
    {
        std::vector<RenderCase> cases;

        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrMuComp);
        for (const auto& p : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrMuComp, p);
            REQUIRE (vals.size() == 8u);
            std::array<float, 8> arr {};
            for (size_t i = 0; i < 8; ++i)
                arr[i] = vals[i];
            const bool isExt = arr[dsp::mrMuComp::extScIndex] >= 0.5f;
            cases.push_back ({ "preset:" + p.id, arr, isExt, false });
        }

        for (int tc = 0; tc < 6; ++tc)
        {
            cases.push_back ({ "tc:" + std::to_string (tc),
                               { 4.0f, 6.0f, static_cast<float> (tc), 80.0f, 5.0f, 2.0f, 0.0f, 1.0f },
                               false, false });
        }

        cases.push_back ({ "ext_sc_disconnected_fallback",
                           { 2.0f, 6.5f, 0.0f, 80.0f, 7.0f, 1.5f, 1.0f, 1.0f },
                           false, false });

        cases.push_back ({ "dry_mix_identity",
                           { 12.0f, 8.5f, 0.0f, 180.0f, 9.0f, 6.0f, 0.0f, 0.0f },
                           false, false });

        cases.push_back ({ "bypass",
                           { 12.0f, 8.5f, 0.0f, 180.0f, 9.0f, 6.0f, 0.0f, 1.0f },
                           false, true });

        std::vector<float> all;
        for (const auto& c : cases)
        {
            const auto buf = renderMuCompCase (c);
            all.insert (all.end(), buf.begin(), buf.end());
        }
        return all;
    }

    double measureMuCompDspMs (int blocks, int blockSize, bool active)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrMuComp);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, blockSize);
        fx->setParam (dsp::mrMuComp::inputGainIndex, 3.0f);
        fx->setParam (dsp::mrMuComp::thresholdIndex, active ? 4.5f : 0.0f);
        fx->setParam (dsp::mrMuComp::timeConstantIndex, 1.0f);
        fx->setParam (dsp::mrMuComp::scFilterIndex, 120.0f);
        fx->setParam (dsp::mrMuComp::dcBiasIndex, 3.5f);
        fx->setParam (dsp::mrMuComp::outputGainIndex, 2.0f);
        fx->setParam (dsp::mrMuComp::extScIndex, 0.0f);
        fx->setParam (dsp::mrMuComp::mixIndex, 1.0f);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (blockSize)), r (static_cast<size_t> (blockSize));
        for (int i = 0; i < blockSize; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            l[static_cast<size_t> (i)] = active ? (0.65f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t))) : 0.0f;
            r[static_cast<size_t> (i)] = active ? (0.55f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 330.0 * t))) : 0.0f;
        }

        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
            fx->process (l.data(), r.data(), blockSize, nullptr, nullptr, 120.0);
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli> (t1 - t0).count();
    }

    // Generates a realistic 6-second history curve from real Mr MUComp DSP processing for headless QA screenshots
    std::vector<MrMuCompView::HistorySample> buildRealDspHistoryFixture (const std::array<float, 8>& params,
                                                                         bool provideKey,
                                                                         float& outFinalRaw,
                                                                         float& outFinalSmooth)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrMuComp);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < 8; ++i)
            fx->setParam (i, params[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int steps = 181; // 6.0 s at 30 Hz
        constexpr int samplesPerTick = 1600; // 48000 / 30
        std::vector<float> l (samplesPerTick), r (samplesPerTick), scL (samplesPerTick), scR (samplesPerTick);
        std::vector<MrMuCompView::HistorySample> out;
        out.reserve (steps);

        float smooth = 0.0f;
        float raw = 0.0f;
        int sampleClock = 0;
        for (int step = 0; step < steps; ++step)
        {
            const double stepT = static_cast<double> (step) / 30.0;
            for (int i = 0; i < samplesPerTick; ++i)
            {
                const double t = static_cast<double> (sampleClock++) / 48000.0;
                const double beat = provideKey ? (t * 2.0) : (t * 1.45);
                const double frac = beat - std::floor (beat);
                const float env = static_cast<float> (0.12 + 0.85 * std::exp (-frac * (provideKey ? 6.5 : 3.2)));
                l[static_cast<size_t> (i)] = env * 0.65f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t));
                r[static_cast<size_t> (i)] = env * 0.60f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 277.0 * t));
                const double kFrac = (t * 2.0) - std::floor (t * 2.0);
                const float kEnv = static_cast<float> (std::exp (-kFrac * 8.0));
                scL[static_cast<size_t> (i)] = kEnv * 0.45f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 90.0 * t));
                scR[static_cast<size_t> (i)] = kEnv * 0.45f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 90.0 * t));
            }
            fx->process (l.data(), r.data(), samplesPerTick,
                         provideKey ? scL.data() : nullptr,
                         provideKey ? scR.data() : nullptr, 120.0);
            raw = std::clamp (fx->gainReductionDb(), -30.0f, 0.0f);
            smooth = MrMuCompView::smoothMeterStep (smooth, raw, true);
            out.push_back ({ stepT, raw, smooth, true });
        }
        outFinalRaw = raw;
        outFinalSmooth = smooth;
        return out;
    }
}

TEST_CASE ("Mr MUComp v5.1 static source invariants: zero Colours::, zero hex literals, pure ASCII, LF",
           "[ui][mrMuComp][v51][static]")
{
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    const std::array<const char*, 3> files {{
        "src/app/views/MrMuCompView.h",
        "src/app/views/MrMuCompView.cpp",
        "tests/app/MrMuCompViewTests.cpp"
    }};
    for (const char* rel : files)
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Auditing static invariants in: " << rel);
        if (std::string (rel).find ("Tests.cpp") == std::string::npos)
        {
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
            CHECK (text.find ("Play demo") == std::string::npos);
            CHECK (text.find ("Meter demo") == std::string::npos);
        }
        int nonAscii = 0;
        int crCount = 0;
        for (const unsigned char ch : text)
        {
            if (ch > 127u)
                ++nonAscii;
            if (ch == '\r')
                ++crCount;
        }
        CHECK (nonAscii == 0);
        CHECK (crCount == 0);
    }
}

TEST_CASE ("Mr MUComp v5.1 meter calibration, elliptical angle, 30 Hz ballistics, negative-zero & span",
           "[ui][mrMuComp][v51][meter]")
{
    // Exact 9-knot VU scale calibration
    CHECK (MrMuCompView::grDbToVuNorm (-20.0f) == Approx (0.00f));
    CHECK (MrMuCompView::grDbToVuNorm (-15.0f) == Approx (0.12f));
    CHECK (MrMuCompView::grDbToVuNorm (-10.0f) == Approx (0.27f));
    CHECK (MrMuCompView::grDbToVuNorm ( -7.0f) == Approx (0.41f));
    CHECK (MrMuCompView::grDbToVuNorm ( -5.0f) == Approx (0.54f));
    CHECK (MrMuCompView::grDbToVuNorm ( -3.0f) == Approx (0.68f));
    CHECK (MrMuCompView::grDbToVuNorm ( -2.0f) == Approx (0.78f));
    CHECK (MrMuCompView::grDbToVuNorm ( -1.0f) == Approx (0.89f));
    CHECK (MrMuCompView::grDbToVuNorm (  0.0f) == Approx (1.00f));

    // Midpoint interpolation & over-range / non-finite clamping
    CHECK (MrMuCompView::grDbToVuNorm (-12.5f) == Approx (0.195f));
    CHECK (MrMuCompView::grDbToVuNorm (-30.0f) == Approx (0.00f));
    CHECK (MrMuCompView::grDbToVuNorm (  5.0f) == Approx (1.00f));
    CHECK (MrMuCompView::grDbToVuNorm (std::numeric_limits<float>::quiet_NaN()) == Approx (1.00f));

    // Elliptical angle formula: -0.68 + 1.34 * norm
    CHECK (MrMuCompView::vuNormToAngleRad (0.0f) == Approx (-0.68f));
    CHECK (MrMuCompView::vuNormToAngleRad (1.0f) == Approx (0.66f));

    // 30 Hz ballistics: attack 0.65, recovery 0.18, clamp [-20..0], near-zero snap, NaN rejection
    CHECK (MrMuCompView::smoothMeterStep (0.0f, 0.0f, true) == Approx (0.0f));
    CHECK (MrMuCompView::smoothMeterStep (0.0f, std::numeric_limits<float>::quiet_NaN(), true) == Approx (0.0f));
    CHECK (MrMuCompView::smoothMeterStep (0.0f, -std::numeric_limits<float>::infinity(), true) == Approx (0.0f));
    CHECK (MrMuCompView::smoothMeterStep (0.0f, -10.0f, true) == Approx (-6.5f));
    CHECK (MrMuCompView::smoothMeterStep (-10.0f, 0.0f, true) == Approx (-8.2f));
    // Over-range -28 dB clamps target to -20 dB
    CHECK (MrMuCompView::smoothMeterStep (0.0f, -28.0f, true) == Approx (-13.0f));
    float v = 0.0f;
    for (int i = 0; i < 40; ++i)
        v = MrMuCompView::smoothMeterStep (v, -28.0f, true);
    CHECK (v == Approx (-20.0f).margin (0.001f));
    // Bypass forces target to 0
    CHECK (MrMuCompView::smoothMeterStep (-10.0f, -15.0f, false) == Approx (-8.2f));
    // Near-zero snap
    CHECK (MrMuCompView::smoothMeterStep (-0.02f, 0.0f, true) == Approx (0.0f));

    // Negative-zero suppression
    CHECK (MrMuCompView::formatGrDb (0.0f) == "0.0 dB");
    CHECK (MrMuCompView::formatGrDb (-0.0001f) == "0.0 dB");
    CHECK (MrMuCompView::formatGrDb (-0.04f) == "0.0 dB");
    CHECK (MrMuCompView::formatGrDb (-6.1f) == "-6.1 dB");
    CHECK (MrMuCompView::formatGrDb (-20.0f) == "-20.0 dB");

    // Modern history dynamic spans (8, 16, 20, 32 dB)
    CHECK (MrMuCompView::chooseHistorySpanDb (0.0f) == 8);
    CHECK (MrMuCompView::chooseHistorySpanDb (7.9f) == 8);
    CHECK (MrMuCompView::chooseHistorySpanDb (8.1f) == 16);
    CHECK (MrMuCompView::chooseHistorySpanDb (16.0f) == 16);
    CHECK (MrMuCompView::chooseHistorySpanDb (16.5f) == 20);
    CHECK (MrMuCompView::chooseHistorySpanDb (20.0f) == 20);
    CHECK (MrMuCompView::chooseHistorySpanDb (24.5f) == 32);
    CHECK (MrMuCompView::chooseHistorySpanDb (30.0f) == 32);
}

TEST_CASE ("Mr MUComp v5.1 full contract, 8 presets, Classic/Modern, A/B, Ext SC, I/O bypass, Looks, zoom & parity",
           "[ui][mrMuComp][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedScaleBefore = MrMuCompView::loadDefaultScale();

    // 1. Verify exact 8-parameter contract & 0-sample latency
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMuComp);
    REQUIRE (specs.size() == 8u);
    CHECK (std::string (specs[0].id) == "input_gain");
    CHECK (specs[0].min == Approx (-24.0f));
    CHECK (specs[0].max == Approx (24.0f));
    CHECK (specs[0].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[1].id) == "threshold");
    CHECK (specs[1].min == Approx (0.0f));
    CHECK (specs[1].max == Approx (10.0f));
    CHECK (specs[1].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[2].id) == "time_constant");
    CHECK (dsp::choiceCount (specs[2]) == 6);
    CHECK (specs[2].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[3].id) == "sc_filter");
    CHECK (specs[3].min == Approx (20.0f));
    CHECK (specs[3].max == Approx (1000.0f));
    CHECK (specs[3].defaultValue == Approx (20.0f));
    CHECK (specs[3].logarithmic);
    CHECK (std::string (specs[4].id) == "dc_bias");
    CHECK (specs[4].min == Approx (0.0f));
    CHECK (specs[4].max == Approx (10.0f));
    CHECK (specs[4].defaultValue == Approx (2.0f));
    CHECK (std::string (specs[5].id) == "output_gain");
    CHECK (specs[5].min == Approx (-24.0f));
    CHECK (specs[5].max == Approx (24.0f));
    CHECK (specs[5].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[6].id) == "ext_sc");
    CHECK (specs[6].toggle);
    CHECK (specs[6].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[7].id) == "mix");
    CHECK (specs[7].min == Approx (0.0f));
    CHECK (specs[7].max == Approx (1.0f));
    CHECK (specs[7].defaultValue == Approx (1.0f));

    auto dspFx = dsp::createEffect (dsp::EffectType::mrMuComp);
    REQUIRE (dspFx != nullptr);
    dspFx->prepare (48000.0, 256);
    CHECK (dspFx->latencySamples() == 0);

    // 2. Host session on Ch 4 with Ch 1 Kick available as external sidechain source
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 5)
        song.mixer.resize (5);
    song.mixer[1].name = "Kick";
    song.mixer[2].name = "Snare";
    song.mixer[3].name = "Vocal";
    song.mixer[4].name = "Bus";
    const auto fxId = song.addEffect (4, "mrMuComp");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    applyLook ("moss-signal");
    lnf.applyTokens();

    MrMuCompView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.sendLookAndFeelChange();
    view.setSize (720, 360);

    // Production opens on Init / Clean (NEVER Vocal Glue demo state)
    CHECK (view.currentPresetName() == "Init / Clean");
    CHECK (! view.isPresetDirty());
    CHECK (! view.isModernMeterView());
    CHECK (! view.isBypassed());
    CHECK (view.displayedReductionDb() == Approx (0.0f));
    CHECK (view.channelContextText() == "Ch 4");
    CHECK (view.controlsDrawerParamCount() == 8);
    CHECK (view.presetCount() >= 8);
    CHECK (! view.canDeleteCurrentPreset());

    // 3. All 8 factory presets + exact parameter recall + Restore + User preset Save/Delete
    {
        const auto& factory = dsp::builtInPresets (dsp::EffectType::mrMuComp);
        REQUIRE (factory.size() == 8u);
        for (size_t i = 0; i < factory.size(); ++i)
        {
            view.applyPresetByIndex (static_cast<int> (i));
            CHECK (view.currentPresetName() == juce::String::fromUTF8 (factory[i].name.c_str()));
            CHECK (! view.isPresetDirty());
            CHECK (! view.canDeleteCurrentPreset());
            const auto* fx = studio.project().findEffect (fxId);
            REQUIRE (fx != nullptr);
            const auto expected = dsp::valuesFor (dsp::EffectType::mrMuComp, factory[i]);
            for (size_t p = 0; p < 8u; ++p)
                CHECK (fx->params.at (specs[p].id) == Approx (expected[p]).margin (1.0e-4f));
        }

        // Dirty detection & Restore active preset
        view.applyPresetByIndex (1); // Vocal Glue
        CHECK (view.commitValueText (dsp::mrMuComp::inputGainIndex, "+6.5 dB"));
        CHECK (view.isPresetDirty());
        CHECK (studio.project().findEffect (fxId)->params.at ("input_gain") == Approx (6.5f));
        view.restoreActivePreset();
        CHECK (! view.isPresetDirty());
        CHECK (studio.project().findEffect (fxId)->params.at ("input_gain") == Approx (3.0f));

        // Factory delete protection
        CHECK (! view.deleteCurrentUserPreset());

        // User preset save + delete round-trip
        const juce::String testPresetName = "QA Temp MUComp Preset";
        CHECK (view.commitValueText (dsp::mrMuComp::thresholdIndex, "5.5"));
        CHECK (view.saveUserPresetByName (testPresetName));
        CHECK (view.currentPresetName() == testPresetName);
        CHECK (view.canDeleteCurrentPreset());
        CHECK (view.deleteCurrentUserPreset());
    }

    // 4. Typed input, 6 stepped time constants, DC Bias ratio, Threshold dB/dial, SC Filter Off & 1 kHz, Mix 0%
    {
        view.applyPresetByIndex (0); // Init / Clean
        for (int pos = 1; pos <= 6; ++pos)
        {
            CHECK (view.commitValueText (dsp::mrMuComp::timeConstantIndex, juce::String (pos)));
            CHECK (studio.project().findEffect (fxId)->params.at ("time_constant") == Approx (static_cast<float> (pos - 1)));
            CHECK (view.formattedParamValue (dsp::mrMuComp::timeConstantIndex).startsWith (juce::String (pos) + " "));
        }

        // Threshold dial & negative dB entry
        CHECK (view.commitValueText (dsp::mrMuComp::thresholdIndex, "-18 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (4.5f));
        CHECK (view.formattedParamValue (dsp::mrMuComp::thresholdIndex, false).contains ("-18.0dB"));
        CHECK (view.formattedParamValue (dsp::mrMuComp::thresholdIndex, true) == "4.5");

        // DC Bias ratio display (b=2 -> 2.5:1)
        CHECK (view.commitValueText (dsp::mrMuComp::dcBiasIndex, "2"));
        CHECK (view.formattedParamValue (dsp::mrMuComp::dcBiasIndex, false).contains ("2.5:1"));
        CHECK (dsp::mrMuComp::dcBiasKneeDb (2.0f) == Approx (14.8f));

        // SC Filter Off <= 20.5 Hz and 1 kHz
        CHECK (view.commitValueText (dsp::mrMuComp::scFilterIndex, "Off"));
        CHECK (studio.project().findEffect (fxId)->params.at ("sc_filter") == Approx (20.0f));
        CHECK (view.formattedParamValue (dsp::mrMuComp::scFilterIndex) == "Off");
        CHECK (view.commitValueText (dsp::mrMuComp::scFilterIndex, "1 kHz"));
        CHECK (studio.project().findEffect (fxId)->params.at ("sc_filter") == Approx (1000.0f));
        CHECK (view.formattedParamValue (dsp::mrMuComp::scFilterIndex) == "1000 Hz");

        // Mix 0% dry
        CHECK (view.commitValueText (dsp::mrMuComp::mixIndex, "0%"));
        CHECK (studio.project().findEffect (fxId)->params.at ("mix") == Approx (0.0f));
        CHECK (view.formattedParamValue (dsp::mrMuComp::mixIndex) == "0%");
    }

    // 5. Classic / Modern view switching: display-only, retains 6s history, never recomputes past samples, cache efficiency
    {
        view.applyPresetByIndex (1); // Vocal Glue
        const auto paramsBefore = studio.project().findEffect (fxId)->params;
        const bool dirtyBefore = view.isPresetDirty();

        // Prime initial cache
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        const int buildsAfterInit = view.rackCacheRebuildCount();

        // Feed live ticks while in Classic mode
        for (int i = 0; i < 12; ++i)
            view.stepMeterTickForTest (-6.0f - static_cast<float> (i % 4), 10.0 + static_cast<double> (i) / 30.0);
        CHECK (view.historyValidCount() == 12);
        CHECK (view.historySpanDb() == 16);

        // Painting dynamic Classic needle updates MUST NOT rebuild static rack cache
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (view.rackCacheRebuildCount() == buildsAfterInit);

        // Switch to Modern: display-only, retains history, preserves all 8 params & dirty state
        view.setModernMeterView (true);
        CHECK (view.isModernMeterView());
        CHECK (view.historyValidCount() == 12);
        CHECK (studio.project().findEffect (fxId)->params == paramsBefore);
        CHECK (view.isPresetDirty() == dirtyBefore);
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        const int buildsModern = view.rackCacheRebuildCount();
        CHECK (buildsModern == buildsAfterInit + 1);

        // Over-range -25 dB triggers analog stop & expands Modern span to 32 dB without rebuilding static cache
        for (int i = 12; i < 20; ++i)
            view.stepMeterTickForTest (-25.0f, 10.0 + static_cast<double> (i) / 30.0);
        CHECK (view.isOverAnalogStop());
        CHECK (view.rawReductionDb() == Approx (-25.0f));
        CHECK (view.displayedReductionDb() >= -20.0f);
        CHECK (view.historySpanDb() == 32);
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (view.rackCacheRebuildCount() == buildsModern);

        // Moving a knob does NOT recompute past history count
        const int histBeforeKnob = view.historyValidCount();
        CHECK (view.commitValueText (dsp::mrMuComp::thresholdIndex, "7.0"));
        CHECK (view.historyValidCount() == histBeforeKnob);

        view.setModernMeterView (false);
    }

    // 6. A/B comparison & both copy directions (preserving host routing and bypass)
    {
        view.applyPresetByIndex (1); // Vocal Glue in Bank A (threshold = 4.5)
        view.setSidechainChannel (1);
        CHECK (view.activeAbSlotIndex() == 0);
        view.selectSlot (1); // Switch to Bank B
        CHECK (view.activeAbSlotIndex() == 1);
        CHECK (view.commitValueText (dsp::mrMuComp::thresholdIndex, "8.0"));
        // Copy B -> A
        view.copyActiveSlotToOther();
        view.selectSlot (0); // Back to Bank A -> should now have 8.0 and still have sidechain = 1
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (8.0f));
        CHECK (studio.project().findEffect (fxId)->sidechain == 1);

        // Change A to 2.0 and copy A -> B
        CHECK (view.commitValueText (dsp::mrMuComp::thresholdIndex, "2.0"));
        view.copyActiveSlotToOther();
        view.selectSlot (1);
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (2.0f));
        CHECK (studio.project().findEffect (fxId)->sidechain == 1);
        view.selectSlot (0);
    }

    // 7. Ext SC & Key routing separation, No key internal fallback, self-route guard
    {
        view.setSidechainChannel (-1);
        view.applyPresetByIndex (7); // Sidechain Pump (Ext): ext_sc = 1
        CHECK (studio.project().findEffect (fxId)->params.at ("ext_sc") == Approx (1.0f));
        CHECK (! view.hasValidExternalKey());
        CHECK (view.extScStatusText() == "No key");
        CHECK (view.keyButtonText().contains ("Internal"));

        // Self-route (Ch 4 -> Ch 4) rejected
        view.setSidechainChannel (4);
        CHECK (studio.project().findEffect (fxId)->sidechain == -1);
        CHECK (! view.hasValidExternalKey());

        // Valid external key (Ch 1 Kick -> Ch 4) accepted
        view.setSidechainChannel (1);
        CHECK (studio.project().findEffect (fxId)->sidechain == 1);
        CHECK (view.hasValidExternalKey());
        CHECK (view.extScStatusText() == "Ch 1");
        CHECK (view.keyButtonText().contains ("Ch 1 Kick"));

        // Turning Ext SC off retains chosen Key while displaying Internal detector
        view.toggleExtSc();
        CHECK (studio.project().findEffect (fxId)->params.at ("ext_sc") == Approx (0.0f));
        CHECK (studio.project().findEffect (fxId)->sidechain == 1);
        CHECK (view.extScStatusText() == "Internal");
    }

    // 8. I/O <-> Active bypass sync + single Undo step
    {
        CHECK (! view.isBypassed());
        view.toggleBypass();
        CHECK (view.isBypassed());
        CHECK (studio.project().findEffect (fxId)->bypassed);
        studio.undo();
        CHECK (! view.isBypassed());
        CHECK (! studio.project().findEffect (fxId)->bypassed);
    }

    // 9. Controls drawer open/close
    {
        CHECK (! view.isControlsDrawerOpen());
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        CHECK (countNonUniformPixels (view.createComponentSnapshot (view.getLocalBounds(), false)) > 10000);
        view.setControlsDrawerOpen (false);
        CHECK (! view.isControlsDrawerOpen());
    }

    // 10. All 14 factory Looks + External JSON custom Look + all zoom steps (50..200%, 84/85%) + reduced motion; ZERO param mutations
    {
        const auto paramsBefore = studio.project().findEffect (fxId)->params;
        for (const auto& lk : factoryLooks())
        {
            applyLook (lk.id);
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
        }

        // Custom external JSON Look
        {
            auto customDoc = lookToThemeDocument (factoryLooks().front());
            customDoc.id = "custom-cobalt-qa";
            customDoc.name = "Cobalt QA";
            customDoc.colours["accent"] = 0xff38bdf8u;
            customDoc.colours["panel"]  = 0xff101622u;
            customDoc.colours["raised"] = 0xff172032u;
            applyThemeDocument (customDoc);
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
        }

        applyLook ("moss-signal");
        lnf.applyTokens();
        view.sendLookAndFeelChange();

        for (const float sc : { 0.5f, 0.75f, 0.84f, 0.85f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            view.setSize (juce::roundToInt (720.0f * sc), juce::roundToInt (360.0f * sc));
            CHECK (view.currentScale() == Approx (sc).margin (0.015f));
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 5000);
        }

        view.setReducedMotionOverride (true);
        CHECK (view.isReducedMotionActive());
        view.setReducedMotionOverride (std::nullopt);

        CHECK (studio.project().findEffect (fxId)->params == paramsBefore);

        MrMuCompView::saveDefaultScale (1.25f);
        CHECK (MrMuCompView::loadDefaultScale() == Approx (1.25f));
        MrMuCompView::resetDefaultScale();
        CHECK (MrMuCompView::loadDefaultScale() == Approx (1.0f));
        MrMuCompView::saveDefaultScale (savedScaleBefore);
    }

    // 11. QA Evidence Capture & Bit-Exact Audio Parity vs Baseline
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRMUCOMP_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Bit-exact audio parity check
        const auto afterAudio = renderAllMuCompParityCases();
        {
            std::ofstream af (outDir / "audio_mrmucomp.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }

        const auto baselineFileStr = juce::SystemStats::getEnvironmentVariable ("MS_MRMUCOMP_BASELINE_AUDIO", "");
        if (baselineFileStr.isNotEmpty())
        {
            std::ifstream bf (baselineFileStr.toStdString(), std::ios::binary);
            REQUIRE (bf.good());
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            float maxDelta = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDelta = std::max (maxDelta, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDelta == 0.0f);
            CHECK (afterAudio == beforeAudio);
        }

        // Helper for building capture studios cleanly on Master or Ch 4
        Studio masterStudio;
        const auto masterFxId = masterStudio.project().addEffect (0, "mrMuComp");
        masterStudio.changed();

        Studio ch4Studio;
        auto& s4 = ch4Studio.project();
        if (s4.mixer.size() < 5)
            s4.mixer.resize (5);
        s4.mixer[1].name = "Kick";
        s4.mixer[2].name = "Snare";
        s4.mixer[3].name = "Vocal";
        s4.mixer[4].name = "Bus";
        const auto ch4FxId = s4.addEffect (4, "mrMuComp");
        ch4Studio.changed();

        // CPU measurement (closed DSP, open idle, open active Classic & Modern)
        const double closedDspMs = measureMuCompDspMs (1000, 256, true);

        MrMuCompView mView (masterStudio, masterFxId);
        mView.setLookAndFeel (&lnf);
        applyLook ("moss-signal");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        mView.setSize (720, 360);

        // Actual 100% Init / Clean (real production default)
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-init-100pct.png");

        const double openIdleDspMs = measureMuCompDspMs (1000, 256, false);
        const auto pIdle0 = std::chrono::steady_clock::now();
        for (int f = 0; f < 30; ++f)
            (void) mView.createComponentSnapshot (mView.getLocalBounds(), false);
        const auto pIdle1 = std::chrono::steady_clock::now();
        const double openIdleUi30Ms = std::chrono::duration<double, std::milli> (pIdle1 - pIdle0).count();

        const double openActiveDspMs = measureMuCompDspMs (1000, 256, true);
        mView.applyPresetByIndex (1); // Vocal Glue
        const auto pAct0 = std::chrono::steady_clock::now();
        for (int f = 0; f < 30; ++f)
        {
            mView.setPreviewTelemetryForTest (-4.0f - static_cast<float> (f % 8), -4.0f - static_cast<float> (f % 6));
            (void) mView.createComponentSnapshot (mView.getLocalBounds(), false);
        }
        const auto pAct1 = std::chrono::steady_clock::now();
        const double openActiveUi30Ms = std::chrono::duration<double, std::milli> (pAct1 - pAct0).count();
        mView.clearPreviewTelemetryForTest();

        {
            std::ofstream cf (outDir / "cpu_after.txt", std::ios::binary);
            cf << std::fixed << std::setprecision (3);
            cf << "sampleRate=48000\nblockSize=256\nblocks=1000\n";
            cf << "dspClosedMs=" << closedDspMs << "\n";
            cf << "dspOpenIdleMs=" << openIdleDspMs << "\n";
            cf << "dspOpenActiveMs=" << openActiveDspMs << "\n";
            cf << "uiOpenIdle30FramesMs=" << openIdleUi30Ms << "\n";
            cf << "uiOpenActive30FramesMs=" << openActiveUi30Ms << "\n";
        }

        // Real DSP history curves for Frame 01/02 (Vocal Glue) and Frame 03 (Sidechain Pump Ext)
        float vgRaw = 0.0f, vgSmooth = 0.0f;
        const auto vgHist = buildRealDspHistoryFixture ({ 3.0f, 4.5f, 1.0f, 120.0f, 3.5f, 2.0f, 0.0f, 1.0f }, false, vgRaw, vgSmooth);

        float scRaw = 0.0f, scSmooth = 0.0f;
        const auto scHist = buildRealDspHistoryFixture ({ 0.0f, 6.5f, 0.0f, 80.0f, 7.0f, 1.5f, 1.0f, 1.0f }, true, scRaw, scSmooth);

        // --- FRAME 01: Moss & Signal, Classic, Vocal Glue (960x480 matching SVG 1:1) ---
        applyLook ("moss-signal");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        mView.setSize (960, 480);
        mView.applyPresetByIndex (1); // Vocal Glue
        mView.setModernMeterView (false);
        mView.setPreviewTelemetryForTest (-6.1f, -6.1f);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-frame01-classic-vocal-glue.png");

        // --- FRAME 02: Moss & Signal, Modern, Vocal Glue (960x480) ---
        mView.setModernMeterView (true);
        mView.setPreviewHistoryForTest (vgHist, 6.0);
        mView.setPreviewTelemetryForTest (vgRaw, vgSmooth);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-frame02-modern-vocal-glue.png");

        // --- FRAME 03: Porcelain, Modern, Sidechain Pump (Ext) on Ch 4 with Ch 1 Kick (960x480) ---
        MrMuCompView ch4View (ch4Studio, ch4FxId);
        ch4View.setLookAndFeel (&lnf);
        applyLook ("porcelain");
        lnf.applyTokens();
        ch4View.sendLookAndFeelChange();
        ch4View.setSize (960, 480);
        ch4View.applyPresetByIndex (7); // Sidechain Pump (Ext)
        ch4View.setSidechainChannel (1); // Ch 1 Kick
        ch4View.setModernMeterView (true);
        ch4View.setPreviewHistoryForTest (scHist, 6.0);
        ch4View.setPreviewTelemetryForTest (scRaw, scSmooth);
        savePng (ch4View.createComponentSnapshot (ch4View.getLocalBounds(), false), outDir / "actual-frame03-porcelain-ext-sc.png");

        // --- FRAME 04: Studio Night, Classic, Sidechain Pump (Ext) on Master -> No key warning (960x480) ---
        applyLook ("studio-night");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        mView.setSize (960, 480);
        mView.applyPresetByIndex (7); // Sidechain Pump (Ext)
        mView.setModernMeterView (false);
        mView.setPreviewTelemetryForTest (-5.4f, -5.4f);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-frame04-studio-night-no-key.png");

        // --- FRAME 05: High Contrast, compact 50% (360x180 & 480x240), Classic, Init / Clean silence ---
        applyLook ("high-contrast");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        mView.applyPresetByIndex (0); // Init / Clean
        mView.setModernMeterView (false);
        mView.clearPreviewTelemetryForTest();
        mView.resetMeterHistory();
        mView.setSize (480, 240);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-frame05-high-contrast-compact.png");
        mView.setSize (360, 180);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-50pct-high-contrast.png");

        // --- FRAME 06: Moss & Signal, compact Parallel Crunch, Modern, Bypassed (I/O & Active agree) ---
        applyLook ("moss-signal");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        mView.applyPresetByIndex (3); // Parallel Crunch (Mix 35%)
        mView.setModernMeterView (true);
        mView.toggleBypass();
        mView.setSize (480, 240);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-frame06-compact-bypassed.png");
        mView.toggleBypass(); // Restore active

        // --- Scale sweep: 50%, 100%, 150%, 200% (Moss & Signal, Classic Vocal Glue) ---
        mView.applyPresetByIndex (1);
        mView.setModernMeterView (false);
        mView.setPreviewTelemetryForTest (-6.1f, -6.1f);
        mView.setSize (360, 180);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-scale-50pct.png");
        mView.setSize (720, 360);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-scale-100pct.png");
        mView.setSize (1080, 540);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-scale-150pct.png");
        mView.setSize (1440, 720);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-scale-200pct.png");

        // --- Extra Looks: Dusk Rose, Paper Atelier, External JSON custom, Reduced Motion, Controls Drawer ---
        mView.setSize (720, 360);
        applyLook ("dusk-rose");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-look-dusk-rose.png");

        applyLook ("paper-atelier");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-look-paper-atelier.png");

        {
            auto customDoc = lookToThemeDocument (factoryLooks().front());
            customDoc.id = "custom-cobalt-qa";
            customDoc.name = "Cobalt QA";
            customDoc.colours["accent"] = 0xff38bdf8u;
            customDoc.colours["panel"]  = 0xff101622u;
            customDoc.colours["raised"] = 0xff172032u;
            applyThemeDocument (customDoc);
            lnf.applyTokens();
            mView.sendLookAndFeelChange();
            savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-look-custom-json.png");
        }

        // Controls drawer open + reduced motion
        applyLook ("moss-signal");
        lnf.applyTokens();
        mView.sendLookAndFeelChange();
        mView.setReducedMotionOverride (true);
        mView.setControlsDrawerOpen (true);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-controls-drawer.png");
        mView.setControlsDrawerOpen (false);
        mView.setReducedMotionOverride (std::nullopt);

        // Over-range analog stop state (-25.0 dB raw wet GR -> clamped -20.0 dB analog stop)
        mView.setModernMeterView (false);
        mView.setPreviewTelemetryForTest (-25.0f, -20.0f);
        savePng (mView.createComponentSnapshot (mView.getLocalBounds(), false), outDir / "actual-over-range-stop.png");
        mView.clearPreviewTelemetryForTest();

        applyLook ("studio-night");
        lnf.applyTokens();
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
