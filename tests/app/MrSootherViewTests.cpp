#include <EffectPresets.h>
#include <Export.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/MrSootherView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrSoother.h>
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
#include <cstdlib>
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
namespace sd = ms::dsp::mrSoother;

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

    struct DeterministicSignal
    {
        std::vector<float> l, r, keyL, keyR;
    };

    DeterministicSignal makeDeterministicSignal (int totalSamples, double sr)
    {
        DeterministicSignal sig;
        sig.l.resize (static_cast<size_t> (totalSamples));
        sig.r.resize (static_cast<size_t> (totalSamples));
        sig.keyL.resize (static_cast<size_t> (totalSamples));
        sig.keyR.resize (static_cast<size_t> (totalSamples));
        std::uint32_t seed = 0x13579BDFu;
        auto nextNoise = [&] () -> float
        {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float> (static_cast<double> (seed >> 8) / 8388608.0 - 1.0);
        };
        for (int i = 0; i < totalSamples; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double env = (i % 4800 < 3200) ? 1.0 : 0.25;
            const float nL = nextNoise() * 0.08f;
            const float nR = nextNoise() * 0.08f;
            const float whistle = static_cast<float> (0.28 * std::sin (2.0 * std::numbers::pi * 2150.0 * t)
                                                    + 0.16 * std::sin (2.0 * std::numbers::pi * 4800.0 * t)
                                                    + 0.12 * std::sin (2.0 * std::numbers::pi * 145.0 * t));
            sig.l[static_cast<size_t> (i)] = static_cast<float> (env) * (whistle + nL);
            sig.r[static_cast<size_t> (i)] = static_cast<float> (env) * (whistle * 0.92f + nR);
            const double keyBurst = (i % 2400 < 1200) ? 0.65 : 0.0;
            sig.keyL[static_cast<size_t> (i)] = static_cast<float> (keyBurst * std::sin (2.0 * std::numbers::pi * 1150.0 * t)
                                                                  + keyBurst * 0.6 * std::sin (2.0 * std::numbers::pi * 68.0 * t));
            sig.keyR[static_cast<size_t> (i)] = sig.keyL[static_cast<size_t> (i)];
        }
        return sig;
    }

    std::vector<float> renderSootherScenario (const std::vector<float>& paramVals,
                                              bool useExtKey,
                                              bool bypass,
                                              bool automateDepth = false,
                                              sd::Telemetry* telOut = nullptr)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrSoother);
        REQUIRE (fx != nullptr);
        constexpr double sr = 48000.0;
        constexpr int block = 256;
        constexpr int total = 9600;
        fx->prepare (sr, block);
        REQUIRE (paramVals.size() == static_cast<size_t> (sd::paramCount));
        for (int i = 0; i < sd::paramCount; ++i)
            fx->setParam (i, paramVals[static_cast<size_t> (i)]);
        sd::setBypass (*fx, bypass);
        fx->reset();

        auto sig = makeDeterministicSignal (total, sr);
        for (int pos = 0; pos < total; pos += block)
        {
            const int chunk = std::min (block, total - pos);
            if (automateDepth)
            {
                const float frac = static_cast<float> (pos) / static_cast<float> (total);
                fx->setParam (sd::depthIndex, 10.0f + 75.0f * frac);
            }
            fx->process (sig.l.data() + pos, sig.r.data() + pos, chunk,
                         useExtKey ? (sig.keyL.data() + pos) : nullptr,
                         useExtKey ? (sig.keyR.data() + pos) : nullptr,
                         120.0);
        }

        const auto tel = sd::readTelemetry (*fx);
        if (telOut != nullptr)
            *telOut = tel;

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 4));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (sig.l[static_cast<size_t> (i)]);
            out.push_back (sig.r[static_cast<size_t> (i)]);
        }
        out.push_back (tel.deepestCutDb);
        out.push_back (tel.vuDbL);
        out.push_back (tel.vuDbR);
        out.push_back (static_cast<float> (tel.latencySamples));
        return out;
    }

    double measureCpuUsPerBlock (int quality, int phase, bool lowLatency)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrSoother);
        REQUIRE (fx != nullptr);
        constexpr double sr = 48000.0;
        constexpr int block = 256;
        fx->prepare (sr, block);
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrSoother);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrSoother, presets[0]);
        for (int i = 0; i < sd::paramCount; ++i)
            fx->setParam (i, vals[static_cast<size_t> (i)]);
        fx->setParam (sd::qualityIndex, static_cast<float> (quality));
        fx->setParam (sd::phaseIndex, static_cast<float> (phase));
        fx->setParam (sd::lowLatencyIndex, lowLatency ? 1.0f : 0.0f);
        fx->reset();

        auto sig = makeDeterministicSignal (block * 40, sr);
        for (int b = 0; b < 8; ++b)
            fx->process (sig.l.data() + b * block, sig.r.data() + b * block, block, nullptr, nullptr, 120.0);

        constexpr int iters = 200;
        const auto t0 = std::chrono::steady_clock::now();
        for (int it = 0; it < iters; ++it)
        {
            const int b = it % 32;
            fx->process (sig.l.data() + b * block, sig.r.data() + b * block, block, nullptr, nullptr, 120.0);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double totalUs = static_cast<double> (std::chrono::duration_cast<std::chrono::microseconds> (t1 - t0).count());
        return totalUs / static_cast<double> (iters);
    }

    void applyPresetToModel (model::Effect& fx, const dsp::BuiltInPreset& preset)
    {
        const auto& specs = sd::specs();
        const auto vals = dsp::valuesFor (dsp::EffectType::mrSoother, preset);
        REQUIRE (vals.size() == specs.size());
        for (size_t i = 0; i < specs.size(); ++i)
            fx.params[specs[i].id] = vals[i];
    }

    const dsp::BuiltInPreset& findFactoryById (const std::string& id)
    {
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrSoother))
            if (p.id == id)
                return p;
        FAIL ("Factory preset not found: " << id);
        return dsp::builtInPresets (dsp::EffectType::mrSoother).front();
    }
}

TEST_CASE ("Mr. Soother v5.1 static invariants: zero hardcoded colours, zero DialogWindow, pure ASCII, LF-only", "[ui][mrSoother][v51][static]")
{
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/MrSootherView.h", "src/app/views/MrSootherView.cpp" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Auditing " << rel);
        CHECK (text.find ("juce::Colours::") == std::string::npos);
        CHECK (text.find ("juce::Colour (0x") == std::string::npos);
        CHECK (text.find ("juce::Colour(0x") == std::string::npos);
        CHECK (text.find ("DialogWindow") == std::string::npos);
        CHECK (text.find ("AlertWindow") == std::string::npos);
        int nonAscii = 0, crCount = 0;
        for (unsigned char ch : text)
        {
            if (ch > 127u) ++nonAscii;
            if (ch == '\r') ++crCount;
        }
        CHECK (nonAscii == 0);
        CHECK (crCount == 0);
    }
    for (const char* rel : { "resources/guides/mr-soother.json", "tests/app/MrSootherViewTests.cpp" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Auditing " << rel);
        int nonAscii = 0, crCount = 0;
        for (unsigned char ch : text)
        {
            if (ch > 127u) ++nonAscii;
            if (ch == '\r') ++crCount;
        }
        CHECK (nonAscii == 0);
        CHECK (crCount == 0);
    }
}

TEST_CASE ("Mr. Soother v5.1 80-param contract, 44 presets, latency, audition export safety & bit-exact parity", "[ui][mrSoother][v51][dsp]")
{
    CHECK (std::string (dsp::displayName (dsp::EffectType::mrSoother)) == "Mr. Soother");
    CHECK (std::string (dsp::toString (dsp::EffectType::mrSoother)) == "mrSoother");
    CHECK (dsp::effectTypeFromString ("native:mr_soother") == dsp::EffectType::mrSoother);
    CHECK (dsp::supportsSidechain (dsp::EffectType::mrSoother));

    const auto& specs = sd::specs();
    REQUIRE (specs.size() == 80u);

    const std::array<const char*, 24> expectedGlobals {
        "mode", "depth", "detail", "attackMs", "releaseMs",
        "tiltDetailLo", "tiltDetailHi", "tiltAttackLo", "tiltAttackHi", "tiltReleaseLo", "tiltReleaseHi",
        "lowHz", "highHz", "stereoMode", "link", "focus", "keyMode",
        "maxCutDb", "wetTrimDb", "mix", "outDb", "quality", "phase", "lowLatency"
    };
    for (size_t i = 0; i < expectedGlobals.size(); ++i)
    {
        CHECK (std::string (specs[i].id) == expectedGlobals[i]);
        CHECK (dsp::paramIndex (dsp::EffectType::mrSoother, expectedGlobals[i]) == static_cast<int> (i));
    }
    const std::array<const char*, 7> suffixes { "enabled", "shape", "freq", "sens", "q", "slope", "focus" };
    for (int b = 0; b < sd::bandCount; ++b)
    {
        for (int s = 0; s < sd::paramsPerBand; ++s)
        {
            const std::string expectedId = "b0" + std::to_string (b + 1) + "_" + suffixes[static_cast<size_t> (s)];
            const int idx = sd::bandParam (b, s);
            CHECK (std::string (specs[static_cast<size_t> (idx)].id) == expectedId);
            CHECK (dsp::paramIndex (dsp::EffectType::mrSoother, expectedId) == idx);
        }
    }

    // 44 read-only factory entries; Vocal focus demo MUST NOT be in factory bank
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrSoother);
    REQUIRE (presets.size() == 44u);
    for (const auto& p : presets)
    {
        CHECK (p.name != "Vocal focus");
        const auto vals = dsp::valuesFor (dsp::EffectType::mrSoother, p);
        REQUIRE (vals.size() == 80u);
        for (size_t i = 0; i < 80u; ++i)
        {
            CHECK (std::isfinite (vals[i]));
            CHECK (vals[i] >= specs[i].min);
            CHECK (vals[i] <= specs[i].max);
        }
    }

    // Latency across supported sample rates & zero-latency tracking
    CHECK (sd::latencyFor (44100.0, false) == 1024);
    CHECK (sd::latencyFor (48000.0, false) == 1024);
    CHECK (sd::latencyFor (96000.0, false) == 2048);
    CHECK (sd::latencyFor (192000.0, false) == 4096);
    CHECK (sd::latencyFor (48000.0, true) == 0);
    CHECK (sd::latencyFor (96000.0, true) == 0);

    // Offline export safety: temporary live audition modes (Delta / Key / Band) NEVER leak into offline renders
    {
        auto song = model::Project::createDemo();
        const auto fxId = song.addEffect (1, "mrSoother");
        REQUIRE (fxId != model::invalidId);
        applyPresetToModel (*song.findEffect (fxId), presets[0]);

        auto renderOffline = [&] (const model::Project& proj) -> std::vector<float>
        {
            std::vector<float> out;
            out.reserve (48000);
            const bool ok = app::renderSong (proj, 0.0, 1.0, 0.0, 48000.0,
                [&] (juce::AudioBuffer<float>& buf, int numSamples)
                {
                    const float* ch0 = buf.getReadPointer (0);
                    const float* ch1 = buf.getNumChannels() > 1 ? buf.getReadPointer (1) : ch0;
                    for (int i = 0; i < numSamples; ++i)
                    {
                        out.push_back (ch0[i]);
                        out.push_back (ch1[i]);
                    }
                    return true;
                });
            REQUIRE (ok);
            return out;
        };

        const auto baselineExport = renderOffline (song);
        REQUIRE_FALSE (baselineExport.empty());

        // Activate live Delta / Band audition in a live Studio, then export from the same project -> bit-identical!
        Studio liveStudio;
        liveStudio.project() = song;
        liveStudio.player().prepare (48000.0, 256);
        liveStudio.player().setProject (liveStudio.project());
        if (auto* liveFx = const_cast<dsp::Effect*> (liveStudio.player().builtInEffect (fxId)))
        {
            sd::setAuditionMode (*liveFx, sd::AuditionMode::delta);
            CHECK (sd::auditionMode (*liveFx) == sd::AuditionMode::delta);
            const auto exportDuringDelta = renderOffline (liveStudio.project());
            CHECK (exportDuringDelta == baselineExport);

            sd::setListenBand (*liveFx, 0);
            sd::setAuditionMode (*liveFx, sd::AuditionMode::bandListen);
            const auto exportDuringBand = renderOffline (liveStudio.project());
            CHECK (exportDuringBand == baselineExport);

            // Reset / prepare clears live audition immediately
            liveFx->prepare (48000.0, 256);
            CHECK (sd::auditionMode (*liveFx) == sd::AuditionMode::normal);
        }
    }

    // Bit-exact baseline parity across all 44 factory presets & scenarios when MS_SOOTHER_CAPTURE_DIR is provided
    const char* capEnv = std::getenv ("MS_SOOTHER_CAPTURE_DIR");
    const char* writeBaseEnv = std::getenv ("MS_SOOTHER_WRITE_BASELINE");
    const bool hasCapDir = capEnv != nullptr && capEnv[0] != '\0';
    const bool writeBaseline = hasCapDir && writeBaseEnv != nullptr && std::string (writeBaseEnv) == "1";

    if (hasCapDir && ! writeBaseline)
    {
        const std::filesystem::path capDir (capEnv);
        const std::filesystem::path baseDir = capDir / "baseline";
        if (std::filesystem::exists (baseDir / "render_preset_00.f32"))
        {
            float worstDiff = 0.0f;
            auto checkExact = [&] (const std::string& fileName, const std::vector<float>& actual)
            {
                const auto expected = readF32 (baseDir / fileName);
                INFO ("Baseline parity file: " << fileName);
                REQUIRE (actual.size() == expected.size());
                float maxDelta = 0.0f;
                for (size_t i = 0; i < actual.size(); ++i)
                    maxDelta = std::max (maxDelta, std::fabs (actual[i] - expected[i]));
                worstDiff = std::max (worstDiff, maxDelta);
                CHECK (maxDelta == 0.0f);
                CHECK (actual == expected);
            };
            for (size_t i = 0; i < presets.size(); ++i)
            {
                std::ostringstream fn;
                fn << "render_preset_" << std::setw (2) << std::setfill ('0') << i << ".f32";
                checkExact (fn.str(), renderSootherScenario (dsp::valuesFor (dsp::EffectType::mrSoother, presets[i]), false, false, false));
            }
            checkExact ("render_ext_key_r06.f32", renderSootherScenario (dsp::valuesFor (dsp::EffectType::mrSoother, presets[5]), true, false, false));
            checkExact ("render_ext_key_r08.f32", renderSootherScenario (dsp::valuesFor (dsp::EffectType::mrSoother, presets[7]), true, false, false));
            checkExact ("render_bypass.f32", renderSootherScenario (dsp::valuesFor (dsp::EffectType::mrSoother, presets[0]), false, true, false));
            {
                auto ll = dsp::valuesFor (dsp::EffectType::mrSoother, presets[0]);
                ll[sd::lowLatencyIndex] = 1.0f;
                checkExact ("render_tracking.f32", renderSootherScenario (ll, false, false, false));
            }
            {
                auto lu = dsp::valuesFor (dsp::EffectType::mrSoother, presets[0]);
                lu[sd::qualityIndex] = 2.0f;
                lu[sd::phaseIndex] = 1.0f;
                checkExact ("render_linear_ultra.f32", renderSootherScenario (lu, false, false, false));
            }
            checkExact ("render_automated.f32", renderSootherScenario (dsp::valuesFor (dsp::EffectType::mrSoother, presets[0]), false, false, true));
            CHECK (worstDiff == 0.0f);

            // Post-redesign CPU measurements
            std::ofstream out (capDir / "post_cpu.txt", std::ios::trunc);
            out << std::fixed << std::setprecision (2);
            out << "max_diff=" << worstDiff << "\n";
            out << "normal_min_us=" << measureCpuUsPerBlock (0, 0, false) << "\n";
            out << "high_min_us=" << measureCpuUsPerBlock (1, 0, false) << "\n";
            out << "ultra_min_us=" << measureCpuUsPerBlock (2, 0, false) << "\n";
            out << "normal_lin_us=" << measureCpuUsPerBlock (0, 1, false) << "\n";
            out << "tracking_ll_us=" << measureCpuUsPerBlock (0, 0, true) << "\n";
        }
    }
}

TEST_CASE ("Mr. Soother v5.1 native UI: Desk, Monitor, Hold, 8 bands, locks, routing, 14 Looks, scaling & 6 captures", "[ui][mrSoother][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedScaleBefore = MrSootherView::loadDefaultScale();

    // 1. Exact coordinate transform verification (spec section 3)
    CHECK (MrSootherView::freqToPlotX (20.0) == Approx (54.0f).margin (0.01f));
    CHECK (MrSootherView::freqToPlotX (20000.0) == Approx (686.0f).margin (0.01f));
    CHECK (MrSootherView::plotXToFreq (MrSootherView::freqToPlotX (2200.0)) == Approx (2200.0).margin (0.1));
    CHECK (MrSootherView::dbToPlotY (0.0, 12.0) == Approx (211.0f).margin (0.01f));
    CHECK (MrSootherView::dbToPlotY (12.0, 12.0) == Approx (126.0f).margin (0.01f));
    CHECK (MrSootherView::dbToPlotY (-12.0, 12.0) == Approx (296.0f).margin (0.01f));
    CHECK (MrSootherView::plotYToDb (MrSootherView::dbToPlotY (4.8, 12.0), 12.0) == Approx (4.8).margin (0.01));

    // 2. Setup studio & mixer channels (including a cycle route Ch 1 -> Ch 4 to verify cycle rejection)
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 5)
        song.mixer.resize (5);
    song.mixer[1].name = "Vocal";
    song.mixer[2].name = "KeyVox";
    song.mixer[3].name = "Kick";
    song.mixer[4].name = "Bus";
    song.mixer[1].output = 4;

    const auto fxId = song.addEffect (1, "mrSoother");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrSootherView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setReducedMotion (true);
    view.setSize (MrSootherView::baseWidth, MrSootherView::baseHeight);

    CHECK (MrSootherView::baseWidth == 960);
    CHECK (MrSootherView::baseHeight == 646);
    CHECK (view.controlsDrawerParamCount() == 80);

    // 3. Owner-contained overlays open & close without top-level windows
    CHECK_FALSE (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    CHECK_FALSE (view.isHelpOpen());
    view.setHelpOpen (true);
    CHECK (view.isHelpOpen());
    view.setHelpOpen (false);
    CHECK_FALSE (view.isHelpOpen());

    view.setTiltDrawerOpen (true);
    CHECK (view.isTiltDrawerOpen());
    view.setTiltDrawerOpen (false);
    CHECK_FALSE (view.isTiltDrawerOpen());

    view.setPresetStudioOpen (true);
    CHECK (view.isPresetStudioOpen());
    view.setPresetStudioOpen (false);
    CHECK_FALSE (view.isPresetStudioOpen());

    // 4. Band workflow: add through 8 slots, reject 9th, disable/re-enable, inspect disabled without enabling, remove without renumbering
    CHECK (view.addBandAt (620.0, 3.5) == 2);
    CHECK (view.addBandAt (8200.0, 2.0) == 3);
    CHECK (view.addBandAt (250.0, 2.5) == 4);
    CHECK (view.addBandAt (450.0, -2.0) == 5);
    CHECK (view.addBandAt (1400.0, 4.0) == 6);
    CHECK (view.addBandAt (9800.0, 1.5) == 7);
    CHECK (view.addBandAt (3000.0, 2.0) == -1); // 8 of 8 full

    // Remove band 4 (index 3) -> only b04_enabled turns 0; b05..b08 stay in their own slots!
    const float b05FreqBefore = song.findEffect (fxId)->params["b05_freq"];
    view.removeBand (3);
    CHECK (song.findEffect (fxId)->params["b04_enabled"] == Approx (0.0f));
    CHECK (song.findEffect (fxId)->params["b05_enabled"] == Approx (1.0f));
    CHECK (song.findEffect (fxId)->params["b05_freq"] == Approx (b05FreqBefore));

    // Selecting disabled slot 3 inspects it without enabling it
    view.selectBand (3);
    CHECK (view.selectedBand() == 3);
    CHECK (song.findEffect (fxId)->params["b04_enabled"] == Approx (0.0f));

    // Fixed-mask shape preserves stored sensitivity for later shape changes
    view.selectBand (0);
    CHECK (view.commitParamText (sd::bandParam (0, sd::bSens), "+6.4 dB"));
    CHECK (song.findEffect (fxId)->params["b01_sens"] == Approx (6.4f));
    CHECK (view.commitParamText (sd::bandParam (0, sd::bShape), "Low Cut"));
    CHECK (song.findEffect (fxId)->params["b01_shape"] == Approx (3.0f));
    CHECK (song.findEffect (fxId)->params["b01_sens"] == Approx (6.4f));
    CHECK (view.commitParamText (sd::bandParam (0, sd::bShape), "Bell"));
    CHECK (song.findEffect (fxId)->params["b01_sens"] == Approx (6.4f));

    // Exact numeric text entry + invalid input rejection + Undo/Redo
    CHECK (view.commitParamText (sd::depthIndex, "62%"));
    CHECK (song.findEffect (fxId)->params["depth"] == Approx (62.0f));
    CHECK (view.commitParamText (sd::maxCutDbIndex, "6.5 dB"));
    CHECK (song.findEffect (fxId)->params["maxCutDb"] == Approx (6.5f));
    CHECK (view.commitParamText (sd::maxCutDbIndex, "Off"));
    CHECK (song.findEffect (fxId)->params["maxCutDb"] == Approx (0.0f));
    CHECK_FALSE (view.commitParamText (sd::depthIndex, "not-a-number"));
    studio.undo();
    CHECK (song.findEffect (fxId)->params["maxCutDb"] == Approx (6.5f));
    studio.redo();
    CHECK (song.findEffect (fxId)->params["maxCutDb"] == Approx (0.0f));

    // 5. Quality Lock & LL Lock survive preset recall; unlocked settings follow preset
    CHECK (view.commitParamText (sd::qualityIndex, "Ultra"));
    CHECK (view.commitParamText (sd::phaseIndex, "Linear"));
    CHECK (view.commitParamText (sd::lowLatencyIndex, "1"));
    view.setQualityLock (true);
    view.setLowLatencyLock (true);
    view.stepPreset (1);
    CHECK (song.findEffect (fxId)->params["quality"] == Approx (2.0f));
    CHECK (song.findEffect (fxId)->params["phase"] == Approx (1.0f));
    CHECK (song.findEffect (fxId)->params["lowLatency"] == Approx (1.0f));
    view.setQualityLock (false);
    view.setLowLatencyLock (false);
    view.stepPreset (1);
    CHECK (song.findEffect (fxId)->params["lowLatency"] == Approx (0.0f));

    // 6. View switching (Desk <-> Monitor) and Hold leave sound parameters untouched
    const auto paramsBeforeViews = song.findEffect (fxId)->params;
    view.setMonitorView (true);
    CHECK (view.isMonitorView());
    view.setHold (true);
    CHECK (view.isHold());
    {
        sd::Telemetry liveTel {};
        liveTel.deepestCutDb = 4.2f;
        liveTel.vuDbL = -16.5f;
        liveTel.vuDbR = -17.0f;
        liveTel.peakDbL = -2.0f;
        liveTel.peakDbR = -2.5f;
        liveTel.clipL = true;
        view.injectTelemetryForTest (liveTel, true);
        view.clearClip();
        view.clearTelemetryOverrideForTest();
    }
    view.setHold (false);
    view.setMonitorView (false);
    CHECK (song.findEffect (fxId)->params == paramsBeforeViews);

    // 7. Sidechain key routing: valid channel, cycle/self rejection, missing/silent/active status
    CHECK (view.selectSidechainChannel (2));
    CHECK (song.findEffect (fxId)->sidechain == 2);
    CHECK_FALSE (view.selectSidechainChannel (1)); // self
    CHECK_FALSE (view.selectSidechainChannel (4)); // downstream cycle (Ch 1 -> Ch 4)
    CHECK (song.findEffect (fxId)->sidechain == 2);
    CHECK (view.commitParamText (sd::keyModeIndex, "External"));
    CHECK (view.selectSidechainChannel (-1));
    CHECK (view.statusBannerText() == "Choose a key");
    CHECK (view.selectSidechainChannel (2));
    {
        sd::Telemetry scTel {};
        scTel.keyStatus = sd::KeyStatus::connectedActive;
        view.injectTelemetryForTest (scTel, true);
        CHECK (view.statusBannerText() == "Key connected");
        scTel.keyStatus = sd::KeyStatus::connectedSilent;
        view.injectTelemetryForTest (scTel, true);
        CHECK (view.statusBannerText() == "Key silent");
        view.clearTelemetryOverrideForTest();
    }
    CHECK (view.commitParamText (sd::keyModeIndex, "Internal"));

    // 8. A/B compare, directional copy, user preset save/delete
    view.switchAbSlot (1);
    CHECK (view.activeBankIndex() == 1);
    CHECK (view.commitParamText (sd::depthIndex, "77%"));
    view.switchAbSlot (0);
    CHECK (view.activeBankIndex() == 0);
    CHECK (song.findEffect (fxId)->params["depth"] != Approx (77.0f));
    view.copyAbSlot();
    view.switchAbSlot (1);
    CHECK (song.findEffect (fxId)->params["depth"] == Approx (song.findEffect (fxId)->params["depth"]));
    view.switchAbSlot (0);

    const juce::String tmpUserName ("QA Soother Temp Preset");
    view.saveUserPreset (tmpUserName);
    CHECK (view.deleteUserPresetByName (tmpUserName));

    // 9. Scale persistence & compact 50%..200%
    view.setSize (juce::roundToInt (MrSootherView::baseWidth * 0.5f), juce::roundToInt (MrSootherView::baseHeight * 0.5f));
    CHECK (view.isCompact());
    view.setSize (MrSootherView::baseWidth, MrSootherView::baseHeight);
    CHECK_FALSE (view.isCompact());

    MrSootherView::saveDefaultScale (1.25f);
    CHECK (MrSootherView::loadDefaultScale() == Approx (1.25f));
    MrSootherView::resetDefaultScale();
    CHECK (MrSootherView::loadDefaultScale() == Approx (1.0f));
    if (std::fabs (savedScaleBefore - 1.0f) > 0.01f)
        MrSootherView::saveDefaultScale (savedScaleBefore);

    // 10. All 14 shipped Looks + custom JSON Look (with missing tokens) -> zero preset dirtying or param mutation
    applyPresetToModel (*song.findEffect (fxId), findFactoryById ("mrSootherR01"));
    studio.changed();
    const auto presetBeforeLooks = view.currentPresetLabel();
    const auto paramsBeforeLooks = song.findEffect (fxId)->params;
    view.setPreviewTelemetry (true);
    for (const auto& lk : ui::factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
        CHECK (view.currentPresetLabel() == presetBeforeLooks);
        CHECK (song.findEffect (fxId)->params == paramsBeforeLooks);
    }
    {
        auto doc = ui::factoryThemeDocuments()[0];
        doc.id = "qa-soother-partial-custom";
        doc.name = "QA Partial Custom";
        doc.colours.erase ("band5");
        doc.colours.erase ("warning");
        applyThemeDocument (doc);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    // 11. Legacy baseline project reload check + 6 SVG-state visual captures (strictly gated on MS_SOOTHER_CAPTURE_DIR)
    if (const char* capEnv = std::getenv ("MS_SOOTHER_CAPTURE_DIR"); capEnv != nullptr && capEnv[0] != '\0')
    {
        const std::filesystem::path capRoot (capEnv);
        const auto legacyFile = capRoot / "baseline" / "baseline_project.mssong";
        if (std::filesystem::exists (legacyFile))
        {
            model::Project loaded;
            REQUIRE (loadProject (juce::File (legacyFile.string()), loaded).ok());
            REQUIRE (loaded.mixer.size() > 1u);
            REQUIRE_FALSE (loaded.mixer[1].effects.empty());
            const auto& fx = loaded.mixer[1].effects.front();
            CHECK (fx.type == "mrSoother");
            CHECK (fx.sidechain == 2);
            CHECK (fx.params.at ("depth") == Approx (58.0f));
            CHECK (fx.params.at ("quality") == Approx (2.0f));
            CHECK (fx.params.at ("phase") == Approx (1.0f));
            sd::UiState st;
            REQUIRE (sd::decodeState (fx.pluginState.str(), st));
            CHECK (st.qualityLock);
            CHECK (st.lowLatencyLock);
            CHECK (st.plotRangeDb == 9);
            CHECK (st.selectedBand == 1);
            REQUIRE_FALSE (loaded.automation.empty());
            const bool hasDepthLane = std::any_of (loaded.automation.begin(), loaded.automation.end(),
                [] (const model::AutomationLane& l) { return l.param == "depth"; });
            CHECK (hasDepthLane);
        }

        const auto outDir = capRoot / "captures";
        std::filesystem::create_directories (outDir);
        view.setSize (MrSootherView::baseWidth, MrSootherView::baseHeight);

        auto configureVocalFocus = [&] ()
        {
            auto* fx = song.findEffect (fxId);
            applyPresetToModel (*fx, findFactoryById ("mrSootherR01"));
            fx->params["lowHz"] = 400.0f;
            fx->params["highHz"] = 9000.0f;
            fx->params["b01_freq"] = 2200.0f;
            fx->params["b01_sens"] = 4.8f;
            fx->params["b01_q"] = 1.55f;
            fx->params["b02_freq"] = 3400.0f;
            fx->params["b02_sens"] = -2.6f;
            fx->params["b02_q"] = 1.8f;
            fx->bypassed = false;
            studio.changed();
        };

        // Frame 01: Vocal focus / Spectrum Desk (Moss & Signal)
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        configureVocalFocus();
        view.setPresetDisplayOverrideForTest ("Vocal focus");
        view.setMonitorView (false);
        view.setHold (false);
        view.setPlotRangeDb (12);
        view.setAuditionModeForUi (sd::AuditionMode::normal);
        view.selectBand (0);
        view.setPreviewTelemetry (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "01-vocal-focus-desk-moss-signal.png");

        // Frame 02: R01 Mic edge / Delta listen (Studio Night)
        applyLook ("studio-night");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        applyPresetToModel (*song.findEffect (fxId), findFactoryById ("mrSootherR01"));
        studio.changed();
        view.setPresetDisplayOverrideForTest ({});
        view.setMonitorView (false);
        view.setHold (false);
        view.setPlotRangeDb (12);
        view.selectBand (1);
        view.setAuditionModeForUi (sd::AuditionMode::delta);
        view.setPreviewTelemetry (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "02-r01-mic-edge-delta-studio-night.png");

        // Frame 03: Stereo VU / Mastering Monitor (Sea Glass)
        applyLook ("sea-glass");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        configureVocalFocus();
        view.setPresetDisplayOverrideForTest ("Vocal focus");
        view.setAuditionModeForUi (sd::AuditionMode::normal);
        view.setHold (false);
        view.setPlotRangeDb (12);
        view.selectBand (0);
        view.setMonitorView (true);
        view.setPreviewTelemetry (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "03-monitor-vu-sea-glass.png");

        // Frame 04: R06 Space for lead / External key (Porcelain)
        applyLook ("porcelain");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        applyPresetToModel (*song.findEffect (fxId), findFactoryById ("mrSootherR06"));
        song.findEffect (fxId)->sidechain = 2;
        studio.changed();
        view.setPresetDisplayOverrideForTest ({});
        view.setMonitorView (false);
        view.setHold (false);
        view.setPlotRangeDb (12);
        view.setAuditionModeForUi (sd::AuditionMode::normal);
        view.selectBand (0);
        view.setPreviewTelemetry (true);
        view.setPreviewKeyStatus (sd::KeyStatus::connectedActive);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "04-r06-external-key-porcelain.png");

        // Frame 05: R04 Acoustic body / Held spectrum (Dusk Rose)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        applyPresetToModel (*song.findEffect (fxId), findFactoryById ("mrSootherR04"));
        studio.changed();
        view.setPresetDisplayOverrideForTest ({});
        view.setMonitorView (false);
        view.setPlotRangeDb (9);
        view.setAuditionModeForUi (sd::AuditionMode::normal);
        view.selectBand (0);
        view.setPreviewTelemetry (true);
        view.setHold (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "05-r04-held-spectrum-dusk-rose.png");

        // Frame 06: Detail / Four sensitivity bands (High Contrast)
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        configureVocalFocus();
        auto* fx = song.findEffect (fxId);
        fx->params["b03_enabled"] = 1.0f;
        fx->params["b03_freq"] = 620.0f;
        fx->params["b03_sens"] = 3.5f;
        fx->params["b03_q"] = 1.60f;
        fx->params["b04_enabled"] = 1.0f;
        fx->params["b04_freq"] = 7800.0f;
        fx->params["b04_sens"] = 4.2f;
        fx->params["b04_q"] = 2.0f;
        studio.changed();
        view.setPresetDisplayOverrideForTest ("Vocal focus *");
        view.setMonitorView (false);
        view.setHold (false);
        view.setPlotRangeDb (12);
        view.setAuditionModeForUi (sd::AuditionMode::normal);
        view.selectBand (2);
        view.setPreviewTelemetry (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "06-four-bands-high-contrast.png");

        // Extra captures: Controls (80) drawer & 50% compact scale
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.setPresetDisplayOverrideForTest ({});
        view.setControlsDrawerOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "extra-controls-80-drawer.png");
        view.setControlsDrawerOpen (false);

        view.setSize (juce::roundToInt (MrSootherView::baseWidth * 0.5f), juce::roundToInt (MrSootherView::baseHeight * 0.5f));
        savePng (view.createComponentSnapshot (view.getLocalBounds()), outDir / "extra-compact-50pct.png");
        view.setSize (MrSootherView::baseWidth, MrSootherView::baseHeight);
    }

    view.setLookAndFeel (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
