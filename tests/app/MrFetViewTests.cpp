#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/EffectEditor.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Dynamics.h>
#include <ms/dsp/Effects.h>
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
#include <limits>
#include <numbers>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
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

    std::vector<float> renderFetDeterministic (const std::array<float, 10>& p, bool useExtKey, bool bypassed = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::fetCompressor);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < 10; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 9600; // 200 ms
        std::vector<float> l (total), r (total), scL (total), scR (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 3200 < 900) ? 0.65f : 0.08f;
            l[static_cast<size_t> (i)] = env * (0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 110.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1120.0 * t))
                                              + 0.10f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 4400.0 * t)));
            r[static_cast<size_t> (i)] = env * (0.50f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 130.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1480.0 * t))
                                              + 0.15f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 3800.0 * t)));
            const float scEnv = (i % 2400 < 600) ? 0.78f : 0.02f;
            scL[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * 65.0 * t));
            scR[static_cast<size_t> (i)] = scEnv * static_cast<float> (std::cos (2.0 * std::numbers::pi * 80.0 * t));
        }

        if (! bypassed)
        {
            for (int pos = 0; pos < total; pos += 256)
            {
                const int chunk = std::min (256, total - pos);
                fx->process (l.data() + pos, r.data() + pos, chunk,
                             useExtKey ? (scL.data() + pos) : nullptr,
                             useExtKey ? (scR.data() + pos) : nullptr,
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
        out.push_back (bypassed ? 0.0f : fx->gainReductionDb());
        return out;
    }

    std::vector<float> renderOptoDeterministic()
    {
        auto fx = dsp::createEffect (dsp::EffectType::optoLeveler);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        fx->reset();

        constexpr int total = 9600;
        std::vector<float> l (total), r (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 4800 < 2400) ? 0.55f : 0.06f;
            l[static_cast<size_t> (i)] = env * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t));
            r[static_cast<size_t> (i)] = env * static_cast<float> (std::cos (2.0 * std::numbers::pi * 330.0 * t));
        }
        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 1));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (fx->gainReductionDb());
        return out;
    }

    std::vector<float> buildFullFetParityVector()
    {
        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };

        append (renderFetDeterministic ({ 0.0f, 0.0f, 3.0f, 5.0f, 4.0f, 0.0f, 20.0f, 0.3f, 1.0f, 1.0f }, false));

        const auto& presets = dsp::builtInPresets (dsp::EffectType::fetCompressor);
        REQUIRE (presets.size() == 15u);
        for (const auto& p : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::fetCompressor, p);
            REQUIRE (vals.size() == 10u);
            std::array<float, 10> arr {};
            for (size_t i = 0; i < 10u; ++i)
                arr[i] = vals[i];
            append (renderFetDeterministic (arr, false));
        }

        append (renderFetDeterministic ({ 10.0f, -4.0f, 2.0f, 6.5f, 4.0f, 1.0f, 120.0f, 0.6f, 0.5f, 1.0f }, true));
        append (renderFetDeterministic ({ 6.0f, -6.0f, 3.0f, 5.0f, 4.0f, 0.0f, 20.0f, 0.8f, 1.0f, 0.0f }, false));
        append (renderFetDeterministic ({ 18.0f, -6.0f, 5.0f, 6.0f, 12.0f, 0.0f, 20.0f, 0.5f, 0.0f, 1.0f }, false));
        append (renderFetDeterministic ({ 8.0f, -3.0f, 3.0f, 5.5f, 8.0f, 0.0f, 300.0f, 0.3f, 1.0f, 1.0f }, false));
        append (renderFetDeterministic ({ 12.0f, -6.0f, 3.0f, 5.0f, 8.0f, 1.0f, 80.0f, 0.5f, 1.0f, 1.0f }, false, true));
        append (renderOptoDeterministic());
        return allAudio;
    }

    /** Runs the REAL Mr FET DSP on a 4-second percussive sequence at 48 kHz and samples gainReductionDb() at 30 Hz (121 frames). */
    std::vector<std::pair<float, float>> buildSampledFetDspHistory (const std::array<float, 10>& params, double freqHz = 240.0, int hitPeriodFrames = 15)
    {
        auto fx = dsp::createEffect (dsp::EffectType::fetCompressor);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 1600);
        for (int i = 0; i < 10; ++i)
            fx->setParam (i, params[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (1600), r (1600);
        std::vector<std::pair<float, float>> trace;
        trace.reserve (121);
        float needle = 0.0f;
        const std::array<float, 8> hitAmps { 0.92f, 0.78f, 0.44f, 0.72f, 0.86f, 0.36f, 0.68f, 0.82f };

        for (int frame = 0; frame < 121; ++frame)
        {
            const bool isHit = (frame % hitPeriodFrames) == 0;
            const float peak = isHit ? hitAmps[static_cast<size_t> ((frame / hitPeriodFrames) % hitAmps.size())] : 0.04f;
            for (int i = 0; i < 1600; ++i)
            {
                const double t = static_cast<double> (frame * 1600 + i) / 48000.0;
                const float env = isHit ? (peak * std::exp (-static_cast<float> (i) / 720.0f)) : 0.03f;
                l[static_cast<size_t> (i)] = env * static_cast<float> (std::sin (2.0 * std::numbers::pi * freqHz * t));
                r[static_cast<size_t> (i)] = env * static_cast<float> (std::cos (2.0 * std::numbers::pi * (freqHz * 1.15) * t));
            }
            fx->process (l.data(), r.data(), 1600, nullptr, nullptr, 120.0);
            const float raw = fx->gainReductionDb();
            needle = (raw < needle) ? raw : (needle + (raw - needle) * 0.2f);
            trace.emplace_back (raw, needle);
        }
        return trace;
    }

    void applyFetPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::fetCompressor);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params.clear();
        const auto& specs = dsp::paramSpecs (dsp::EffectType::fetCompressor);
        const auto vals = dsp::valuesFor (dsp::EffectType::fetCompressor, *it);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();
    }

    double benchmarkDspMs (int blocks)
    {
        auto fx = dsp::createEffect (dsp::EffectType::fetCompressor);
        fx->prepare (48000.0, 256);
        fx->setParam (dsp::fet::inputIndex, 8.5f);
        fx->setParam (dsp::fet::outputIndex, -3.5f);
        fx->setParam (dsp::fet::allIndex, 1.0f);
        fx->setParam (dsp::fet::keyCutIndex, 120.0f);
        fx->setParam (dsp::fet::colourIndex, 0.55f);
        fx->setParam (dsp::fet::mixIndex, 0.3f);
        fx->reset();

        std::vector<float> l (256), r (256);
        for (int i = 0; i < 256; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            l[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t));
            r[static_cast<size_t> (i)] = 0.5f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 220.0 * t));
        }

        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli> (t1 - t0).count();
    }

    double benchmarkEditorPaintMs (EffectEditor& ed, int frames, bool mutateHistory)
    {
        juce::Image canvas (juce::Image::ARGB, ed.getWidth(), ed.getHeight(), true);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; ++i)
        {
            if (mutateHistory)
                ed.pushFetHistorySample (-2.0f - 6.0f * std::abs (std::sin (static_cast<float> (i) * 0.25f)),
                                         100.0 + static_cast<double> (i) / 30.0);
            juce::Graphics g (canvas);
            ed.paintEntireComponent (g, false);
        }
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli> (t1 - t0).count();
    }
}

TEST_CASE ("Mr FET v5.1 contract, DSP math, meter/history/curve, controls, A/B, routing, serialization, parity and captures", "[ui][mrFet]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedBefore = setup::reducedMotionEnabled();
    setup::setReducedMotionEnabled (false);
    StudioLookAndFeel lnf;
    applyLook ("dusk-rose");
    lnf.applyTokens();

    // 1. Exact 10-parameter contract (order, IDs, ranges, defaults, log/toggle flags, latency)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::fetCompressor);
    REQUIRE (specs.size() == 10u);
    struct ExpectedParam { const char* id; float lo, hi, def; bool log, tog; };
    constexpr std::array<ExpectedParam, 10> expected { {
        { "input",    -12.0f,  48.0f,  0.0f, false, false },
        { "output",   -36.0f,  12.0f,  0.0f, false, false },
        { "attack",     1.0f,   7.0f,  3.0f, false, false },
        { "release",    1.0f,   7.0f,  5.0f, false, false },
        { "ratio",      2.0f,  20.0f,  4.0f, true,  false },
        { "all",        0.0f,   1.0f,  0.0f, false, true  },
        { "keyCut",    20.0f, 500.0f, 20.0f, true,  false },
        { "colour",     0.0f,   1.0f,  0.3f, false, false },
        { "mix",        0.0f,   1.0f,  1.0f, false, false },
        { "compress",   0.0f,   1.0f,  1.0f, false, true  }
    } };
    for (size_t i = 0; i < 10u; ++i)
    {
        CHECK (specs[i].id == std::string (expected[i].id));
        CHECK (specs[i].min == Approx (expected[i].lo));
        CHECK (specs[i].max == Approx (expected[i].hi));
        CHECK (specs[i].defaultValue == Approx (expected[i].def));
        CHECK (specs[i].logarithmic == expected[i].log);
        CHECK (specs[i].toggle == expected[i].tog);
    }
    CHECK (dsp::supportsSidechain (dsp::EffectType::fetCompressor));
    {
        auto fx = dsp::createEffect (dsp::EffectType::fetCompressor);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // 2. The 10 original factory presets keep their places (14 with ADR-0225) + paired follow-up IDs + Amp colour only defaults
    const auto& presets = dsp::builtInPresets (dsp::EffectType::fetCompressor);
    REQUIRE (presets.size() == 15u);
    const std::array<std::pair<const char*, const char*>, 10> expectedPresets { {
        { "vocalLeadCatch",   "vocalLeadLevel"  },
        { "vocalRapBite",     "vocalRapLocked"  },
        { "vocalBackingTuck", ""                },
        { "bassPunch",        "bassSmoothLevel" },
        { "acousticPick",     "acousticShimmer" },
        { "electricTighten",  "electricPresence"},
        { "keysPeakTame",     "keysGentle"      },
        { "drumShellSnap",    ""                },
        { "drumBusSmash",     "drumBusGlue"     },
        { "ampColourOnly",    ""                }
    } };
    for (size_t i = 0; i < 10u; ++i)
    {
        CHECK (presets[i].id == expectedPresets[i].first);
        CHECK (presets[i].pairWith == expectedPresets[i].second);
        const auto vals = dsp::valuesFor (dsp::EffectType::fetCompressor, presets[i]);
        REQUIRE (vals.size() == 10u);
    }
    // Amp colour only uses processor defaults for omitted fields
    const auto ampVals = dsp::valuesFor (dsp::EffectType::fetCompressor, presets[9]);
    CHECK (ampVals[dsp::fet::inputIndex]    == Approx (6.0f));
    CHECK (ampVals[dsp::fet::outputIndex]   == Approx (-6.0f));
    CHECK (ampVals[dsp::fet::attackIndex]   == Approx (3.0f));
    CHECK (ampVals[dsp::fet::releaseIndex]  == Approx (5.0f));
    CHECK (ampVals[dsp::fet::ratioIndex]    == Approx (4.0f));
    CHECK (ampVals[dsp::fet::allIndex]      == Approx (0.0f));
    CHECK (ampVals[dsp::fet::keyCutIndex]   == Approx (20.0f));
    CHECK (ampVals[dsp::fet::colourIndex]   == Approx (0.6f));
    CHECK (ampVals[dsp::fet::mixIndex]      == Approx (1.0f));
    CHECK (ampVals[dsp::fet::compressIndex] == Approx (0.0f));

    // 3. attackMs / releaseMs anchors and timing captions (7 is fastest)
    CHECK (dsp::fet::attackMs (1.0f) == Approx (0.8f));
    CHECK (dsp::fet::attackMs (3.0f) == Approx (0.45f));
    CHECK (dsp::fet::attackMs (7.0f) == Approx (0.02f));
    CHECK (dsp::fet::releaseMs (1.0f) == Approx (1100.0f));
    CHECK (dsp::fet::releaseMs (5.0f) == Approx (187.4f).margin (2.0f));
    CHECK (dsp::fet::releaseMs (6.0f) == Approx (100.0f));
    CHECK (dsp::fet::releaseMs (7.0f) == Approx (50.0f));
    CHECK (EffectEditor::formatFetTimingCaption (dsp::fet::attackIndex, 3.0f) == "450 " + juce::String::fromUTF8 ("\xC2\xB5") + "s");
    CHECK (EffectEditor::formatFetTimingCaption (dsp::fet::releaseIndex, 5.0f) == "187 ms");
    CHECK (EffectEditor::formatFetTimingCaption (dsp::fet::releaseIndex, 7.0f) == "50 ms");

    // Quarter-dB precision preserved without rounding
    CHECK (EffectEditor::formatFetParamValue (dsp::fet::outputIndex, -4.25) == "-4.25 dB");
    CHECK (EffectEditor::formatFetParamValue (dsp::fet::outputIndex, -2.25) == "-2.25 dB");
    CHECK (EffectEditor::formatFetParamValue (dsp::fet::inputIndex, 5.5) == "+5.5 dB");
    CHECK (EffectEditor::formatFetParamValue (dsp::fet::keyCutIndex, 20.0) == "Off");
    CHECK (EffectEditor::formatFetParamValue (dsp::fet::keyCutIndex, 80.0) == "80 Hz");

    // 4. Curve detector law & All-mode math (matching Dynamics.cpp)
    CHECK (EffectEditor::fetDetectorLawDb (-30.0f, 4.0f, false, true, false) == Approx (0.0f));
    CHECK (EffectEditor::fetDetectorLawDb (-10.0f, 4.0f, false, true, false) == Approx (-0.28125f).margin (1e-4f)); // 3 dB soft knee at threshold
    CHECK (EffectEditor::fetDetectorLawDb (  0.0f, 4.0f, false, true, false) == Approx (-7.5f));                   // 10 dB over, 4:1 -> -7.5 dB
    CHECK (EffectEditor::fetDetectorLawDb (-10.0f, 4.0f, true,  true, false) == Approx (0.0f));                    // All = hard knee
    CHECK (EffectEditor::fetDetectorLawDb (  0.0f, 4.0f, true,  true, false) == Approx (-11.875f));                // 1.25 * (1/20 - 1) * 10
    CHECK (EffectEditor::fetDetectorLawDb (  0.0f, 4.0f, true,  false, false) == Approx (0.0f));                   // Compress off -> unity
    CHECK (EffectEditor::fetDetectorLawDb (  0.0f, 4.0f, true,  true,  true)  == Approx (0.0f));                   // Bypass -> unity

    // 5. Needle angle formula & over-range digits (0, -2, -5, -10, -15, -20, -25 dB + NaN)
    CHECK (EffectEditor::fetNeedleAngleRadians (  0.0f) == Approx ( 0.82f));
    CHECK (EffectEditor::fetNeedleAngleRadians ( -2.0f) == Approx ( 0.82f - 1.64f * 0.10f));
    CHECK (EffectEditor::fetNeedleAngleRadians ( -5.0f) == Approx ( 0.41f));
    CHECK (EffectEditor::fetNeedleAngleRadians (-10.0f) == Approx ( 0.00f));
    CHECK (EffectEditor::fetNeedleAngleRadians (-15.0f) == Approx (-0.41f));
    CHECK (EffectEditor::fetNeedleAngleRadians (-20.0f) == Approx (-0.82f));
    CHECK (EffectEditor::fetNeedleAngleRadians (-25.0f) == Approx (-0.82f)); // needle clamps at -20 stop
    CHECK (EffectEditor::fetNeedleAngleRadians (std::numeric_limits<float>::quiet_NaN()) == Approx (0.82f));

    CHECK (EffectEditor::formatFetGainReduction (  0.0f, false, true, true)  == "0.0 dB");
    CHECK (EffectEditor::formatFetGainReduction ( -3.1f, false, true, true)  == "-3.1 dB");
    CHECK (EffectEditor::formatFetGainReduction (-25.0f, false, true, true)  == "-25.0 dB"); // over-range preserved in digits!
    CHECK (EffectEditor::formatFetGainReduction (-10.0f, false, true, false) == "--");       // missing telemetry distinct from 0 dB
    CHECK (EffectEditor::formatFetGainReduction (-10.0f, true,  true, true)  == "0.0 dB");
    CHECK (EffectEditor::formatFetGainReduction (-10.0f, false, false, true) == "0.0 dB");

    // 6. Real EffectEditor interaction: all 10 controls, History/Curve views, History ring, A/B, Controls drawer, routing, serialization
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 5)
        song.mixer.resize (5);
    song.mixer[1].name = "Kick";
    song.mixer[2].name = "Vocal";
    song.mixer[3].name = "Bass";
    song.mixer[4].name = "Lead";

    const auto fetMasterId = song.addEffect (0, "fetCompressor");
    const auto fetCh4Id    = song.addEffect (4, "fetCompressor");
    const auto optoId      = song.addEffect (0, "optoLeveler");
    REQUIRE (fetMasterId != model::invalidId);
    REQUIRE (fetCh4Id != model::invalidId);
    REQUIRE (optoId != model::invalidId);
    studio.changed();

    // Sidechain routing policy: Master admits only self; Ch 4 admits Ch 1..3 (and excludes self)
    CHECK_FALSE (song.canRoute (1, 0));
    CHECK (song.canRoute (1, 4));
    CHECK (song.canRoute (2, 4));
    CHECK (song.canRoute (3, 4));

    EffectEditor fetEd (studio, fetMasterId);
    fetEd.setLookAndFeel (&lnf);
    fetEd.setSize (960, 508);
    CHECK (fetEd.visiblePrimaryControlCount() == 10);
    CHECK (fetEd.controlsDrawerParamCount() == 10);

    auto paramOrDef = [&] (model::Id id, const char* pid, float def) -> float
    {
        const auto* e = studio.project().findEffect (id);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (pid);
        return it != e->params.end() ? it->second : def;
    };

    // View switching never mutates parameters or preset state
    const auto paramsBeforeViews = studio.project().findEffect (fetMasterId)->params;
    const auto presetBeforeViews = fetEd.currentPresetLabel();
    CHECK (fetEd.fetViewMode() == 0);
    fetEd.setFetViewMode (1);
    CHECK (fetEd.fetViewMode() == 1);
    fetEd.setFetViewMode (0);
    CHECK (fetEd.fetViewMode() == 0);
    CHECK (studio.project().findEffect (fetMasterId)->params == paramsBeforeViews);
    CHECK (fetEd.currentPresetLabel() == presetBeforeViews);

    // Inline numeric typing for all 8 dials + toggles + undo/redo + All preserves stored ratio
    REQUIRE (fetEd.commitFetValueText (dsp::fet::inputIndex,   "+6.25 dB"));
    REQUIRE (fetEd.commitFetValueText (dsp::fet::outputIndex,  "-4.25 dB"));
    REQUIRE (fetEd.commitFetValueText (dsp::fet::attackIndex,  "2.50"));
    REQUIRE (fetEd.commitFetValueText (dsp::fet::releaseIndex, "6.50"));
    REQUIRE (fetEd.commitFetValueText (dsp::fet::ratioIndex,   "8.0:1"));
    REQUIRE (fetEd.commitFetValueText (dsp::fet::keyCutIndex,  "120 Hz"));
    REQUIRE (fetEd.commitFetValueText (dsp::fet::colourIndex,  "55%"));
    REQUIRE (fetEd.commitFetValueText (dsp::fet::mixIndex,     "30%"));
    CHECK_FALSE (fetEd.commitFetValueText (dsp::fet::inputIndex, "not-a-number"));

    CHECK (paramOrDef (fetMasterId, "input",   0.0f) == Approx (6.25f));
    CHECK (paramOrDef (fetMasterId, "output",  0.0f) == Approx (-4.25f));
    CHECK (paramOrDef (fetMasterId, "attack",  3.0f) == Approx (2.5f));
    CHECK (paramOrDef (fetMasterId, "release", 5.0f) == Approx (6.5f));
    CHECK (paramOrDef (fetMasterId, "ratio",   4.0f) == Approx (8.0f));
    CHECK (paramOrDef (fetMasterId, "keyCut", 20.0f) == Approx (120.0f));
    CHECK (paramOrDef (fetMasterId, "colour",  0.3f) == Approx (0.55f));
    CHECK (paramOrDef (fetMasterId, "mix",     1.0f) == Approx (0.30f));

    // Toggle All ON -> stored ratio MUST remain 8.0 and return when All toggles OFF
    fetEd.setFetToggleParam (dsp::fet::allIndex, true);
    CHECK (paramOrDef (fetMasterId, "all", 0.0f) == Approx (1.0f));
    CHECK (paramOrDef (fetMasterId, "ratio", 4.0f) == Approx (8.0f));
    fetEd.setFetToggleParam (dsp::fet::allIndex, false);
    CHECK (paramOrDef (fetMasterId, "all", 0.0f) == Approx (0.0f));
    CHECK (paramOrDef (fetMasterId, "ratio", 4.0f) == Approx (8.0f));

    // Undo / redo
    studio.undo();
    CHECK (paramOrDef (fetMasterId, "all", 0.0f) == Approx (1.0f));
    studio.redo();
    CHECK (paramOrDef (fetMasterId, "all", 0.0f) == Approx (0.0f));

    // Controls - 10 drawer open/close & sync
    fetEd.setControlsDrawerOpen (true);
    CHECK (fetEd.isControlsDrawerOpen());
    fetEd.setControlsDrawerOpen (false);
    CHECK_FALSE (fetEd.isControlsDrawerOpen());

    // Bounded 4s history ring, auto-range, damped return, stale clear on bypass & Compress off
    fetEd.clearFetHistory();
    CHECK (fetEd.fetHistoryCapacity() == 121);
    CHECK (fetEd.fetHistoryValidCount() == 0);
    for (int i = 0; i < 160; ++i)
        fetEd.pushFetHistorySample ((i % 20 == 0) ? -14.0f : -2.0f, static_cast<double> (i) / 30.0);
    CHECK (fetEd.fetHistoryValidCount() <= 121);
    CHECK (fetEd.fetHistoryValidCount() > 100);
    CHECK (fetEd.fetHistorySpanDb() == Approx (24.0f));

    // Damped needle return (immediate drop, 20% return per tick)
    fetEd.clearFetHistory();
    fetEd.pushFetHistorySample (-10.0f, 1.0);
    CHECK (fetEd.fetCurrentNeedleDb() == Approx (-10.0f));
    fetEd.pushFetHistorySample (0.0f, 1.033);
    CHECK (fetEd.fetCurrentNeedleDb() == Approx (-8.0f)); // 20% return toward 0

    // Compress off clears stale history & needle
    fetEd.setFetToggleParam (dsp::fet::compressIndex, false);
    CHECK (fetEd.fetHistoryValidCount() == 0);
    CHECK (fetEd.fetCurrentNeedleDb() == Approx (0.0f));
    fetEd.setFetToggleParam (dsp::fet::compressIndex, true);

    // Bypass clears stale history & needle
    fetEd.pushFetHistorySample (-12.0f, 2.0);
    CHECK (fetEd.fetHistoryValidCount() == 1);
    if (auto* e = studio.project().findEffect (fetMasterId))
        e->bypassed = true;
    studio.changed();
    CHECK (fetEd.fetHistoryValidCount() == 0);
    CHECK (fetEd.fetCurrentNeedleDb() == Approx (0.0f));
    if (auto* e = studio.project().findEffect (fetMasterId))
        e->bypassed = false;
    studio.changed();

    // A/B bank isolation, directional copy, and restore
    fetEd.selectBank (1);
    REQUIRE (fetEd.commitFetValueText (dsp::fet::inputIndex, "+15.0 dB"));
    fetEd.selectBank (0);
    CHECK (paramOrDef (fetMasterId, "input", 0.0f) == Approx (6.25f));
    fetEd.copyActiveBankToOther();
    fetEd.selectBank (1);
    CHECK (paramOrDef (fetMasterId, "input", 0.0f) == Approx (6.25f));
    fetEd.restoreActiveBankToPreset();
    CHECK (paramOrDef (fetMasterId, "input", 0.0f) == Approx (0.0f));
    fetEd.selectBank (0);

    // Dry Mix = 0% still reports non-zero wet detector GR in DSP
    {
        auto fx = dsp::createEffect (dsp::EffectType::fetCompressor);
        fx->prepare (48000.0, 512);
        fx->setParam (dsp::fet::inputIndex, 18.0f);
        fx->setParam (dsp::fet::mixIndex, 0.0f);
        fx->setParam (dsp::fet::compressIndex, 1.0f);
        fx->reset();
        std::vector<float> l (1024, 0.5f), r (1024, 0.5f);
        fx->process (l.data(), r.data(), 1024, nullptr, nullptr, 120.0);
        CHECK (fx->gainReductionDb() < -5.0f);
    }

    // Project save / reopen serialization preserves all 10 FET parameters + sidechain
    {
        if (auto* e = studio.project().findEffect (fetCh4Id))
            e->sidechain = 2;
        applyFetPresetToEffect (studio, fetCh4Id, "vocalLeadCatch");
        const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("ms-mrfet-roundtrip-" + juce::Uuid().toString().substring (0, 8) + ".mssong");
        REQUIRE (saveProject (studio.project(), tmp).ok());
        model::Project loaded;
        REQUIRE (loadProject (tmp, loaded).ok());
        REQUIRE (loaded.mixer.size() > 4u);
        REQUIRE (! loaded.mixer[4].effects.empty());
        const auto* reloaded = &loaded.mixer[4].effects[0];
        CHECK (reloaded->type == "fetCompressor");
        CHECK (reloaded->sidechain == 2);
        CHECK (reloaded->params.at ("input") == Approx (5.5f));
        CHECK (reloaded->params.at ("output") == Approx (-3.5f));
        CHECK (reloaded->params.at ("release") == Approx (6.5f));
        CHECK (reloaded->params.at ("keyCut") == Approx (80.0f));
        tmp.deleteFile();
    }

    // Static invariants on EffectEditor.h/.cpp and PluginChrome.h/.cpp (zero hex, zero juce::Colours::, pure ASCII)
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/app/views/EffectEditor.h", "src/app/views/EffectEditor.cpp",
                                 "src/app/ui/PluginChrome.h", "src/app/ui/PluginChrome.cpp" })
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Static check: " << rel);
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
            int nonAscii = 0;
            for (unsigned char ch : text)
                if (ch > 127u)
                    ++nonAscii;
            CHECK (nonAscii == 0);
        }
    }

    // 7. Bit-exact audio parity comparison against untouched baseline (when MS_MRFET_BASELINE_DIR is provided)
    const auto allAudio = buildFullFetParityVector();
    const auto baseDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRFET_BASELINE_DIR", "");
    if (baseDirStr.isNotEmpty())
    {
        const auto baseAudioPath = std::filesystem::path (baseDirStr.toStdString()) / "audio_mrfet.f32";
        std::ifstream bf (baseAudioPath, std::ios::binary | std::ios::ate);
        REQUIRE (bf.good());
        const auto bytes = static_cast<size_t> (bf.tellg());
        REQUIRE (bytes == allAudio.size() * sizeof (float));
        std::vector<float> baseAudio (allAudio.size());
        bf.seekg (0);
        bf.read (reinterpret_cast<char*> (baseAudio.data()), static_cast<std::streamsize> (bytes));
        float maxDiff = 0.0f;
        for (size_t i = 0; i < allAudio.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (allAudio[i] - baseAudio[i]));
        CHECK (maxDiff == 0.0f);
    }

    // 8. Visual & CPU capture of ALL 6 SVG states + zoom levels + Looks + edge states + Opto regression
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRFET_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        {
            std::ofstream af (outDir / "audio_mrfet.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (allAudio.data()),
                      static_cast<std::streamsize> (allAudio.size() * sizeof (float)));
        }

        // Frame 01: Default, Dusk Rose, 100% (960x508), real DSP History trace
        if (auto* e = studio.project().findEffect (fetMasterId))
        {
            e->params.clear();
            e->bypassed = false;
            e->sidechain = -1;
        }
        studio.changed();
        applyLook ("dusk-rose");
        lnf.applyTokens();
        fetEd.setFetViewMode (0);
        const auto defaultTrace = buildSampledFetDspHistory ({ 0.0f, 0.0f, 3.0f, 5.0f, 4.0f, 0.0f, 20.0f, 0.3f, 1.0f, 1.0f }, 245.0, 15);
        fetEd.setFetPreviewState (defaultTrace.back().second, defaultTrace, true);
        fetEd.setSize (960, 508);
        fetEd.sendLookAndFeelChange();
        savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-01-default-dusk-rose-100.png");

        // Frame 02: Lead vocal catch, Curve, Ch 4 + Key: 2 Vocal, Dusk Rose, 100%
        EffectEditor ch4Ed (studio, fetCh4Id);
        ch4Ed.setLookAndFeel (&lnf);
        ch4Ed.setSize (960, 508);
        applyFetPresetToEffect (studio, fetCh4Id, "vocalLeadCatch");
        if (auto* e = studio.project().findEffect (fetCh4Id))
        {
            e->bypassed = false;
            e->sidechain = 2;
        }
        studio.changed();
        ch4Ed.setFetViewMode (1);
        ch4Ed.setFetPreviewState (-0.6f, {}, true);
        ch4Ed.sendLookAndFeelChange();
        savePng (ch4Ed.createComponentSnapshot (ch4Ed.getLocalBounds(), false), outDir / "after-02-lead-vocal-curve-ch4-100.png");

        // Frame 03: Drum bus smash, High Contrast, All buttons On, 30% Mix, 100%
        applyFetPresetToEffect (studio, fetMasterId, "drumBusSmash");
        applyLook ("high-contrast");
        lnf.applyTokens();
        fetEd.setFetViewMode (0);
        const auto smashTrace = buildSampledFetDspHistory ({ 8.5f, -3.5f, 1.0f, 7.0f, 20.0f, 1.0f, 120.0f, 0.55f, 0.3f, 1.0f }, 160.0, 15);
        fetEd.setFetPreviewState (smashTrace.back().second, smashTrace, true);
        fetEd.setSize (960, 508);
        fetEd.sendLookAndFeelChange();
        savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-03-drum-bus-smash-hc-100.png");

        // Frame 04: Amp colour only, Paper Atelier (light theme), Compress Off, Active On, 0.0 dB needle
        applyFetPresetToEffect (studio, fetMasterId, "ampColourOnly");
        applyLook ("paper-atelier");
        lnf.applyTokens();
        fetEd.setFetViewMode (0);
        fetEd.setFetPreviewState (0.0f, {}, true);
        fetEd.setSize (960, 508);
        fetEd.sendLookAndFeelChange();
        savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-04-amp-colour-only-paper-100.png");

        // Frame 05: Bass punch at 50% (480x254), Studio Night, Ch 4 + Key: 1 Kick
        applyFetPresetToEffect (studio, fetCh4Id, "bassPunch");
        if (auto* e = studio.project().findEffect (fetCh4Id))
        {
            e->bypassed = false;
            e->sidechain = 1;
        }
        studio.changed();
        applyLook ("studio-night");
        lnf.applyTokens();
        ch4Ed.setFetViewMode (0);
        const auto bassTrace = buildSampledFetDspHistory ({ 5.5f, -3.5f, 3.0f, 5.5f, 4.0f, 0.0f, 60.0f, 0.55f, 1.0f, 1.0f }, 115.0, 12);
        ch4Ed.setFetPreviewState (bassTrace.back().second, bassTrace, true);
        ch4Ed.setSize (480, 254);
        ch4Ed.sendLookAndFeelChange();
        savePng (ch4Ed.createComponentSnapshot (ch4Ed.getLocalBounds(), false), outDir / "after-05-bass-punch-50.png");

        // Frame 06: Bypassed at 50% (480x254), Reduced Motion, Dusk Rose
        setup::setReducedMotionEnabled (true);
        applyLook ("dusk-rose");
        lnf.applyTokens();
        if (auto* e = studio.project().findEffect (fetCh4Id))
            e->bypassed = true;
        studio.changed();
        ch4Ed.setFetPreviewState (0.0f, {}, true);
        ch4Ed.setSize (480, 254);
        ch4Ed.sendLookAndFeelChange();
        savePng (ch4Ed.createComponentSnapshot (ch4Ed.getLocalBounds(), false), outDir / "after-06-bypassed-reduced-50.png");
        setup::setReducedMotionEnabled (false);
        ch4Ed.setLookAndFeel (nullptr);

        // Zoom threshold & scale sweeps (69%, 70%, 125%, 150%, 200%)
        if (auto* e = studio.project().findEffect (fetMasterId))
        {
            e->params.clear();
            e->bypassed = false;
        }
        studio.changed();
        applyLook ("dusk-rose");
        lnf.applyTokens();
        fetEd.setFetViewMode (0);
        fetEd.setFetPreviewState (defaultTrace.back().second, defaultTrace, true);
        for (const auto& [pct, fname] : std::vector<std::pair<int, const char*>> {
                 {  69, "after-zoom-69.png"  },
                 {  70, "after-zoom-70.png"  },
                 { 125, "after-zoom-125.png" },
                 { 150, "after-zoom-150.png" },
                 { 200, "after-zoom-200.png" } })
        {
            const float sc = static_cast<float> (pct) * 0.01f;
            fetEd.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
            fetEd.sendLookAndFeelChange();
            savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / fname);
        }
        fetEd.setSize (960, 508);

        // External JSON custom theme document
        {
            auto doc = ui::factoryThemeDocuments()[0];
            doc.id = model::theme::generateUserThemeId();
            doc.name = "Custom Cobalt Mint";
            doc.colours["accent"] = 0xFF5CE1E6u;
            doc.colours["accentSoft"] = 0x335CE1E6u;
            applyThemeDocument (doc);
            lnf.applyTokens();
            fetEd.sendLookAndFeelChange();
            savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-external-json-custom.png");
        }

        // Missing telemetry state ("--" and strictly blank plot)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        fetEd.setFetPreviewState (std::nullopt, {}, false);
        fetEd.sendLookAndFeelChange();
        savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-missing-telemetry.png");

        // Over-range -25.0 dB state (digits show -25.0 dB while needle clamps at -20 stop)
        fetEd.setFetPreviewState (-25.0f, smashTrace, true);
        fetEd.sendLookAndFeelChange();
        savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-overrange-25db.png");

        // Long preset name / modified state
        applyFetPresetToEffect (studio, fetMasterId, "acousticPick");
        REQUIRE (fetEd.commitFetValueText (dsp::fet::inputIndex, "+5.25 dB"));
        fetEd.setFetPreviewState (-4.2f, defaultTrace, true);
        fetEd.sendLookAndFeelChange();
        savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-long-preset-name.png");

        // Controls - 10 drawer open
        fetEd.setControlsDrawerOpen (true);
        savePng (fetEd.createComponentSnapshot (fetEd.getLocalBounds(), false), outDir / "after-controls-drawer.png");
        fetEd.setControlsDrawerOpen (false);

        // Mr Opto untouched regression capture
        {
            EffectEditor optoEd (studio, optoId);
            optoEd.setLookAndFeel (&lnf);
            optoEd.setSize (960, 508);
            optoEd.sendLookAndFeelChange();
            const auto optoSnap = optoEd.createComponentSnapshot (optoEd.getLocalBounds(), false);
            REQUIRE (optoSnap.isValid());
            CHECK (countNonUniformPixels (optoSnap) > 10000);
            savePng (optoSnap, outDir / "after-opto-init.png");
            optoEd.setLookAndFeel (nullptr);
        }

        // CPU benchmarks (after)
        fetEd.clearFetPreviewState();
        fetEd.setFetViewMode (0);
        const double dspClosedMs = benchmarkDspMs (4000);
        const double paintIdleMs = benchmarkEditorPaintMs (fetEd, 60, false);
        const double paintActiveMs = benchmarkEditorPaintMs (fetEd, 60, true);
        {
            std::ofstream cpu (outDir / "cpu_after.txt", std::ios::binary);
            cpu << std::fixed << std::setprecision (3);
            cpu << "dsp_4000x256_ms=" << dspClosedMs << "\n";
            cpu << "editor_idle_60frames_ms=" << paintIdleMs << "\n";
            cpu << "editor_idle_per_frame_ms=" << (paintIdleMs / 60.0) << "\n";
            cpu << "editor_active_60frames_ms=" << paintActiveMs << "\n";
            cpu << "editor_active_per_frame_ms=" << (paintActiveMs / 60.0) << "\n";
        }
    }

    fetEd.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedBefore);
    applyLook (savedLookBefore);
}
