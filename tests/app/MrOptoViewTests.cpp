#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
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
namespace opto = ms::dsp::opto;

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

    std::vector<float> defaultParamVector (dsp::EffectType type)
    {
        const auto& specs = dsp::paramSpecs (type);
        std::vector<float> v;
        v.reserve (specs.size());
        for (const auto& sp : specs)
            v.push_back (sp.defaultValue);
        return v;
    }

    std::vector<float> renderEffectCase (dsp::EffectType type,
                                         const std::vector<float>& params,
                                         double sr = 48000.0,
                                         int frames = 9600,
                                         bool useExtKey = false,
                                         bool bypassed = false)
    {
        auto fx = dsp::createEffect (type);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (frames)), r (static_cast<size_t> (frames));
        std::vector<float> kL (static_cast<size_t> (frames)), kR (static_cast<size_t> (frames));
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float env = (i % 2400 < 1000) ? 0.65f : 0.12f;
            const float s1 = 0.40f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 110.0 * t));
            const float s2 = 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 920.0 * t));
            const float s3 = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 4800.0 * t));
            l[static_cast<size_t> (i)] = env * (s1 + s2 + s3);
            r[static_cast<size_t> (i)] = env * (0.95f * s1 + 1.02f * s2 - 0.85f * s3);
            const float kEnv = (i % 1600 < 500) ? 0.85f : 0.05f;
            kL[static_cast<size_t> (i)] = kEnv * static_cast<float> (std::sin (2.0 * std::numbers::pi * 180.0 * t));
            kR[static_cast<size_t> (i)] = kL[static_cast<size_t> (i)];
        }

        if (! bypassed)
        {
            for (int pos = 0; pos < frames; pos += 256)
            {
                const int chunk = std::min (256, frames - pos);
                fx->process (l.data() + pos, r.data() + pos, chunk,
                             useExtKey ? (kL.data() + pos) : nullptr,
                             useExtKey ? (kR.data() + pos) : nullptr,
                             120.0);
            }
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames * 2 + 4));
        for (int i = 0; i < frames; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (static_cast<float> (fx->latencySamples()));
        out.push_back (fx->gainReductionDb());
        return out;
    }

    std::vector<float> renderMrOptoParitySuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderEffectCase (dsp::EffectType::optoLeveler, defaultParamVector (dsp::EffectType::optoLeveler)));
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::optoLeveler))
            append (renderEffectCase (dsp::EffectType::optoLeveler, dsp::valuesFor (dsp::EffectType::optoLeveler, p)));

        {
            auto v = defaultParamVector (dsp::EffectType::optoLeveler);
            v[opto::peakReductionIndex] = 65.0f;
            v[opto::mixIndex] = 0.0f;
            append (renderEffectCase (dsp::EffectType::optoLeveler, v));
        }
        append (renderEffectCase (dsp::EffectType::optoLeveler, defaultParamVector (dsp::EffectType::optoLeveler), 48000.0, 9600, true, false));
        append (renderEffectCase (dsp::EffectType::optoLeveler, defaultParamVector (dsp::EffectType::optoLeveler), 48000.0, 4800, false, true));
        append (renderEffectCase (dsp::EffectType::fetCompressor, defaultParamVector (dsp::EffectType::fetCompressor), 48000.0, 4800));
        return all;
    }

    void writeFloatVector (const std::filesystem::path& path, const std::vector<float>& data)
    {
        std::filesystem::create_directories (path.parent_path());
        std::ofstream out (path, std::ios::binary);
        REQUIRE (out.good());
        out.write (reinterpret_cast<const char*> (data.data()), static_cast<std::streamsize> (data.size() * sizeof (float)));
        REQUIRE (out.good());
    }

    std::vector<float> readFloatVector (const std::filesystem::path& path)
    {
        std::ifstream in (path, std::ios::binary | std::ios::ate);
        REQUIRE (in.good());
        const auto bytes = static_cast<size_t> (in.tellg());
        in.seekg (0);
        std::vector<float> data (bytes / sizeof (float));
        in.read (reinterpret_cast<char*> (data.data()), static_cast<std::streamsize> (bytes));
        return data;
    }

    void applyOptoPreset (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto* p = dsp::findBuiltInPreset (presetId);
        REQUIRE (p != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
        const auto vals = dsp::valuesFor (dsp::EffectType::optoLeveler, *p);
        auto* fx = studio.project().findEffect (fxId);
        REQUIRE (fx != nullptr);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            fx->params[specs[i].id] = vals[i];
        studio.changed();
    }

    double measureViewPaintMs (EffectEditor* view, int frames)
    {
        const auto t0 = std::chrono::steady_clock::now();
        if (view != nullptr)
        {
            juce::Image scratch (juce::Image::ARGB, std::max (1, view->getWidth()), std::max (1, view->getHeight()), true);
            for (int i = 0; i < frames; ++i)
            {
                juce::Graphics g (scratch);
                view->paintEntireComponent (g, true);
            }
        }
        else
        {
            auto fx = dsp::createEffect (dsp::EffectType::optoLeveler);
            fx->prepare (48000.0, 256);
            std::vector<float> l (256, 0.25f), r (256, 0.25f);
            for (int i = 0; i < frames * 4; ++i)
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        }
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli> (t1 - t0).count();
    }

    // Builds deterministic illustrative GR traces matching real Opto attack/memory-release ballistics for visual QA captures
    std::pair<std::vector<std::optional<float>>, std::vector<std::optional<float>>> makeRealisticOptoTrace (float peakDepth, float finalGr)
    {
        std::vector<std::optional<float>> raw, needle;
        raw.reserve (180);
        needle.reserve (180);
        float gr = 0.0f, shown = 0.0f;
        for (int i = 0; i < 180; ++i)
        {
            const int phase = i % 26;
            const float target = (phase < 4) ? (-peakDepth * (0.45f + 0.55f * std::sin (static_cast<float> (i) * 0.13f) * std::sin (static_cast<float> (i) * 0.13f))) : 0.0f;
            gr = target < gr ? (gr + (target - gr) * 0.65f) : (gr * 0.86f);
            if (i >= 175)
                gr = gr + (finalGr - gr) * 0.5f;
            shown = gr < shown ? gr : shown + (gr - shown) * 0.2f;
            if (i == 179)
                shown = finalGr;
            raw.push_back (gr);
            needle.push_back (shown);
        }
        return { raw, needle };
    }
}

TEST_CASE ("Mr Opto v5.1 contract, 9-anchor needle math, soft-knee curve, 10 presets and source invariants", "[ui][mrOpto][v51]")
{
    // 1. Exact 7 parameter IDs in order
    const auto& specs = dsp::paramSpecs (dsp::EffectType::optoLeveler);
    REQUIRE (specs.size() == 7);
    const std::array<const char*, 7> ids { "peakReduction", "gain", "limit", "emphasis", "keyCut", "colour", "mix" };
    for (size_t i = 0; i < ids.size(); ++i)
        CHECK (std::string (specs[i].id) == ids[i]);

    CHECK (opto::thresholdDb (40.0f) == Approx (-20.0f));
    CHECK (opto::makeupDb (40.0f) == Approx (0.0f));
    CHECK (opto::thresholdDb (55.0f) == Approx (-27.5f));
    CHECK (opto::makeupDb (48.0f) == Approx (4.0f));

    // 2. All 9 meter anchors + -8 dB interpolation + over-range clamping
    CHECK (EffectEditor::optoNeedleAngleDeg (-20.0f) == Approx (-64.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg (-15.0f) == Approx (-49.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg (-10.0f) == Approx (-33.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg ( -8.0f) == Approx (-22.3333f).margin (0.01f)); // between -10 (-33) and -7 (-17)
    CHECK (EffectEditor::optoNeedleAngleDeg ( -7.0f) == Approx (-17.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg ( -5.0f) == Approx ( -3.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg ( -3.0f) == Approx ( 15.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg ( -2.0f) == Approx ( 29.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg ( -1.0f) == Approx ( 45.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg (  0.0f) == Approx ( 64.0f));
    CHECK (EffectEditor::optoNeedleAngleDeg (-26.0f) == Approx (-64.0f)); // needle stops at -20

    // Numeric GR formatting preserves over-range digits and avoids -0.0 dB
    CHECK (EffectEditor::optoFormatGrDb (-26.0f) == "-26.0 dB");
    CHECK (EffectEditor::optoFormatGrDb ( -8.1f) == "-8.1 dB");
    CHECK (EffectEditor::optoFormatGrDb (-0.02f) == "0.0 dB");
    CHECK (EffectEditor::optoFormatGrDb (  0.0f) == "0.0 dB");

    // 3. Soft-knee leveling curve accuracy
    CHECK (EffectEditor::optoStaticReductionDb (-40.0f, 40.0f, false) == Approx (0.0f));
    CHECK (EffectEditor::optoStaticReductionDb (-20.0f, 40.0f, false) == Approx (-0.833333f).margin (0.005f)); // Compress 3:1, 10 dB knee
    CHECK (EffectEditor::optoStaticReductionDb (-20.0f, 40.0f, true)  == Approx (-0.45f).margin (0.005f));     // Limit 10:1, 4 dB knee
    CHECK (EffectEditor::optoStaticReductionDb ( -5.0f, 40.0f, false) == Approx ((1.0f / 3.0f - 1.0f) * 15.0f).margin (0.005f));
    CHECK (EffectEditor::optoStaticReductionDb ( -5.0f, 40.0f, true)  == Approx ((1.0f / 10.0f - 1.0f) * 15.0f).margin (0.005f));

    // 4. Value formatting & parsing round-trips
    CHECK (EffectEditor::optoFormatParamValue (opto::peakReductionIndex, 40.0) == "40.00");
    CHECK (EffectEditor::optoFormatParamValue (opto::gainIndex, 48.0) == "48.00");
    CHECK (EffectEditor::optoFormatParamValue (opto::limitIndex, 0.0) == "Compress");
    CHECK (EffectEditor::optoFormatParamValue (opto::limitIndex, 1.0) == "Limit");
    CHECK (EffectEditor::optoFormatParamValue (opto::emphasisIndex, 0.25) == "25%");
    CHECK (EffectEditor::optoFormatParamValue (opto::keyCutIndex, 100.0) == "100 Hz");
    CHECK (EffectEditor::optoFormatParamValue (opto::mixIndex, 0.35) == "35%");
    CHECK (*EffectEditor::optoParseParamText (opto::peakReductionIndex, "55.00") == Approx (55.0f));
    CHECK (*EffectEditor::optoParseParamText (opto::keyCutIndex, "120 Hz") == Approx (120.0f));
    CHECK (*EffectEditor::optoParseParamText (opto::mixIndex, "35%") == Approx (0.35f));

    // 5. All 10 factory presets present & 0% Mix still produces wet detector GR
    CHECK (dsp::builtInPresets (dsp::EffectType::optoLeveler).size() == 10);
    {
        auto fx = dsp::createEffect (dsp::EffectType::optoLeveler);
        fx->prepare (48000.0, 256);
        fx->setParam (opto::peakReductionIndex, 70.0f);
        fx->setParam (opto::mixIndex, 0.0f);
        fx->reset();
        std::vector<float> l (4800), r (4800);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.7f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * static_cast<double> (i) / 48000.0));
        const auto dryL = l;
        for (size_t pos = 0; pos < l.size(); pos += 256)
            fx->process (l.data() + pos, r.data() + pos, static_cast<int> (std::min<size_t> (256, l.size() - pos)), nullptr, nullptr, 120.0);
        CHECK (fx->gainReductionDb() < -2.0f); // wet detector still active at 0% Mix!
    }

    // 6. Static hygiene invariants on EffectEditor.h/.cpp
    const std::filesystem::path root (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/EffectEditor.h", "src/app/views/EffectEditor.cpp" })
    {
        const auto text = readWholeFile (root / rel);
        CHECK (text.find ("juce::Colours::") == std::string::npos);
        CHECK (text.find ("juce::Colour (0x") == std::string::npos);
        CHECK (text.find ("juce::Colour(0x") == std::string::npos);
        for (unsigned char c : text)
            CHECK (c <= 127);
    }
}

TEST_CASE ("Mr Opto v5.1 UI interactions: view switch, A/B, drawer, history, bypass & zero Mix", "[ui][mrOpto][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const auto prevLook = currentLook().id;
    const bool prevReduced = setup::reducedMotionEnabled();
    auto restore = [&]
    {
        applyLook (prevLook);
        setup::setReducedMotionEnabled (prevReduced);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    };

    try
    {
        applyLook ("moss-signal");
        lnf.applyTokens();
        setup::setReducedMotionEnabled (false);

        Studio studio;
        auto& song = studio.project();
        if (song.mixer.size() < 5)
            song.mixer.resize (5);
        song.mixer[4].name = "Ch 4";
        const auto fxId = song.addEffect (4, "optoLeveler");
        REQUIRE (fxId != model::invalidId);
        studio.changed();

        EffectEditor view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setSize (960, 508);
        view.resized();

        // Legacy 6-cell strip removed for Opto; Controls - 7 drawer exposes all 7 params
        CHECK (view.visiblePrimaryControlCount() == 0);
        CHECK (view.controlsDrawerParamCount() == 7);
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        view.setControlsDrawerOpen (false);
        CHECK_FALSE (view.isControlsDrawerOpen());

        // History / Curve switching is display-only (never alters params)
        CHECK (view.optoViewMode() == 0);
        const auto beforeParams = song.findEffect (fxId)->params;
        view.setOptoViewMode (1);
        CHECK (view.optoViewMode() == 1);
        CHECK (song.findEffect (fxId)->params == beforeParams);
        view.setOptoViewMode (0);
        CHECK (view.optoViewMode() == 0);

        // Inline numeric commit & mode switch
        REQUIRE (view.commitOptoValueText (opto::peakReductionIndex, "55.00"));
        CHECK (song.findEffect (fxId)->params["peakReduction"] == Approx (55.0f));
        view.setOptoLimitMode (true);
        CHECK (song.findEffect (fxId)->params["limit"] == Approx (1.0f));

        // A/B banks & directional copy both ways
        CHECK (view.activeBankIndex() == 0);
        view.copyActiveBankToOther();
        view.selectBank (1);
        CHECK (view.activeBankIndex() == 1);
        REQUIRE (view.commitOptoValueText (opto::peakReductionIndex, "25.00"));
        view.selectBank (0);
        CHECK (song.findEffect (fxId)->params["peakReduction"] == Approx (55.0f));

        // History ring buffer bounds & gap support + bypass clearing
        CHECK (view.optoHistoryCapacity() == 180);
        view.pushOptoHistorySample (-6.0f, -6.0f);
        view.pushOptoHistorySample (std::nullopt, std::nullopt);
        view.pushOptoHistorySample (-4.0f, -5.2f);
        CHECK (view.optoHistoryValidCount() == 2);
        song.findEffect (fxId)->bypassed = true;
        studio.changed();
        CHECK (view.optoHistoryValidCount() == 0);
        CHECK (view.optoDisplayedGrDb() == Approx (0.0f));
    }
    catch (...)
    {
        restore();
        throw;
    }
    restore();
}

TEST_CASE ("Mr Opto v5.1 visual captures, audio parity, Mr FET isolation and CPU comparison", "[ui][mrOpto][v51][capture]")
{
    const char* modeEnv = std::getenv ("MS_OPTO_CAPTURE_MODE");
    const char* outEnv  = std::getenv ("MS_OPTO_CAPTURE_DIR");
    if (modeEnv == nullptr || outEnv == nullptr)
        return;

    const std::string mode (modeEnv);
    const std::filesystem::path outDir (outEnv);
    std::filesystem::create_directories (outDir);

    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const auto prevLook = currentLook().id;
    const bool prevReduced = setup::reducedMotionEnabled();
    auto restore = [&]
    {
        applyLook (prevLook);
        setup::setReducedMotionEnabled (prevReduced);
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    };

    try
    {
        Studio studio;
        auto& song = studio.project();
        if (song.mixer.size() < 5)
            song.mixer.resize (5);
        song.mixer[2].name = "Lead vocal";
        song.mixer[4].name = "Ch 4";
        const auto optoId = song.addEffect (0, "optoLeveler");
        const auto optoCh4Id = song.addEffect (4, "optoLeveler");
        const auto fetId = song.addEffect (1, "fetCompressor");
        REQUIRE (optoId != model::invalidId);
        REQUIRE (optoCh4Id != model::invalidId);
        REQUIRE (fetId != model::invalidId);
        studio.changed();

        // Bit-exact audio parity (including Mr FET untouched)
        const auto audioVec = renderMrOptoParitySuite();
        writeFloatVector (outDir / "audio_mropto.f32", audioVec);
        if (const char* refEnv = std::getenv ("MS_OPTO_PARITY_REF"))
        {
            const auto refVec = readFloatVector (refEnv);
            REQUIRE (refVec.size() == audioVec.size());
            double maxDiff = 0.0;
            for (size_t i = 0; i < refVec.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (static_cast<double> (refVec[i]) - static_cast<double> (audioVec[i])));
            CHECK (maxDiff == 0.0);
        }

        if (mode == "after")
        {
            applyLook ("moss-signal");
            lnf.applyTokens();

            // Verify Mr FET stays untouched
            {
                EffectEditor fetView (studio, fetId);
                fetView.setLookAndFeel (&lnf);
                fetView.setSize (960, 508);
                fetView.resized();
                savePng (fetView.createComponentSnapshot (fetView.getLocalBounds(), true, 1.0f), outDir / "after-fet-init.png");
            }

            EffectEditor view (studio, optoId);
            view.setLookAndFeel (&lnf);

            auto snap = [&] (EffectEditor& ed, const std::string& filename, int w, int h)
            {
                ed.setSize (w, h);
                ed.resized();
                auto img = ed.createComponentSnapshot (ed.getLocalBounds(), true, 1.0f);
                CHECK (countNonUniformPixels (img) > 100);
                savePng (img, outDir / filename);
            };

            // Frame 01: Moss & Signal, Default, History active (-8.1 dB)
            {
                auto [r, n] = makeRealisticOptoTrace (11.5f, -8.1f);
                view.setOptoViewMode (0);
                view.setOptoPreviewHistory (r, n);
                snap (view, "actual-01-default-moss.png", 960, 508);
            }

            // Frame 02: Moss & Signal, Rap vocal locked, Limit, 90% Mix, Curve (-18.0 dB)
            applyOptoPreset (studio, optoId, "vocalRapLocked");
            view.setOptoViewMode (1);
            view.setOptoPreviewMeter (-18.0f, -18.0f);
            snap (view, "actual-02-rap-curve.png", 960, 508);

            // Frame 03: Porcelain (light Look), Lead vocal level on Ch 4 with external Key
            {
                applyLook ("porcelain");
                lnf.applyTokens();
                song.findEffect (optoCh4Id)->sidechain = 2;
                applyOptoPreset (studio, optoCh4Id, "vocalLeadLevel");
                EffectEditor ch4View (studio, optoCh4Id);
                ch4View.setLookAndFeel (&lnf);
                auto [r, n] = makeRealisticOptoTrace (10.5f, -0.7f);
                ch4View.setOptoViewMode (0);
                ch4View.setOptoPreviewHistory (r, n);
                snap (ch4View, "actual-03-porcelain-extkey.png", 960, 508);
            }

            // Frame 04: Studio Night, Drum bus glue (35% parallel Mix, wet history, -12.2 dB)
            applyLook ("midnight-studio");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            applyOptoPreset (studio, optoId, "drumBusGlue");
            {
                auto [r, n] = makeRealisticOptoTrace (20.5f, -12.2f);
                view.setOptoViewMode (0);
                view.setOptoPreviewHistory (r, n);
                snap (view, "actual-04-drumbus-night.png", 960, 508);
            }

            // Frame 05: High Contrast, Tube colour only, 50% (480x254), silence (0.0 dB at right stop)
            applyLook ("high-contrast");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            applyOptoPreset (studio, optoId, "tubeColourOnly");
            view.setOptoViewMode (0);
            view.clearOptoHistory();
            view.setOptoPreviewMeter (0.0f, 0.0f);
            snap (view, "actual-05-hc-silence-50pct.png", 480, 254);

            // Frame 06: Moss & Signal, Lead vocal on its own, 50% (480x254), Bypassed Curve (unity + dashed stored curve)
            applyLook ("moss-signal");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            applyOptoPreset (studio, optoId, "vocalLeadAlone");
            song.findEffect (optoId)->bypassed = true;
            studio.changed();
            view.setOptoViewMode (1);
            view.setOptoPreviewMeter (0.0f, 0.0f);
            snap (view, "actual-06-bypass-curve-50pct.png", 480, 254);

            // Extra states: 69%, 70%, 125%, 150%, 200%, over-range -26.0 dB, reduced motion, Controls - 7 drawer, External JSON Look
            song.findEffect (optoId)->bypassed = false;
            studio.changed();
            applyOptoPreset (studio, optoId, "vocalLeadLevel");
            {
                auto [r, n] = makeRealisticOptoTrace (12.0f, -8.0f);
                view.setOptoViewMode (0);
                view.setOptoPreviewHistory (r, n);
            }
            snap (view, "actual-69pct.png", 662, 351);
            snap (view, "actual-70pct.png", 672, 356);
            snap (view, "actual-125pct.png", 1200, 635);
            snap (view, "actual-150pct.png", 1440, 762);
            snap (view, "actual-200pct.png", 1920, 1016);

            // Over-range -26.0 dB digits (needle clamped at -20 stop)
            view.setOptoPreviewMeter (-26.0f, -26.0f);
            snap (view, "actual-overrange-26db.png", 960, 508);

            // Controls - 7 drawer open
            view.setControlsDrawerOpen (true);
            snap (view, "actual-controls-drawer.png", 960, 508);
            view.setControlsDrawerOpen (false);

            // External JSON custom theme reload
            {
                const auto factoryDocs = factoryThemeDocuments();
                REQUIRE (! factoryDocs.empty());
                auto customDoc = factoryDocs[0];
                customDoc.id = model::theme::generateUserThemeId();
                customDoc.name = "Opto Amber (JSON)";
                customDoc.colours["accent"]     = 0xff38bdf8u;
                customDoc.colours["accentSoft"] = 0x3338bdf8u;
                const auto jsonStr = model::theme::serializeThemeJson (customDoc);
                const auto parsed = model::theme::parseThemeJson (jsonStr, "opto-amber.mrtheme.json");
                REQUIRE (parsed.ok());
                applyThemeDocument (*parsed.theme);
                lnf.applyTokens();
                view.sendLookAndFeelChange();
                view.setOptoPreviewMeter (-8.1f, -8.1f);
                snap (view, "actual-external-json.png", 960, 508);
            }

            // CPU comparison
            applyLook ("moss-signal");
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            view.setSize (960, 508);
            view.resized();
            const double closedMs = measureViewPaintMs (nullptr, 30);
            const double openMs = measureViewPaintMs (&view, 30);
            std::ofstream cpu (outDir / "cpu_after.txt");
            cpu << std::fixed << std::setprecision (3)
                << "closed_dsp_ms=" << closedMs << "\n"
                << "open_idle_30f_ms=" << openMs << "\n";
        }
    }
    catch (...)
    {
        restore();
        throw;
    }
    restore();
}
