#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/MrGlueView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrGlue.h>
#include <ms/model/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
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

    std::vector<float> renderMrGlueDeterministic (const std::array<float, 7>& p, bool useExtKey)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrGlue);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < 7; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800; // 100 ms
        std::vector<float> l (total), r (total), scL (total), scR (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 1200 < 400) ? 0.85f : 0.12f;
            l[static_cast<size_t> (i)] = env * (0.6f * std::sin (2.0 * std::numbers::pi * 90.0 * t)
                                              + 0.4f * std::sin (2.0 * std::numbers::pi * 880.0 * t));
            r[static_cast<size_t> (i)] = env * (0.5f * std::cos (2.0 * std::numbers::pi * 110.0 * t)
                                              + 0.35f * std::sin (2.0 * std::numbers::pi * 1320.0 * t));
            const float scEnv = (i % 960 < 240) ? 0.9f : 0.05f;
            scL[static_cast<size_t> (i)] = scEnv * std::sin (2.0 * std::numbers::pi * 160.0 * t);
            scR[static_cast<size_t> (i)] = scEnv * std::cos (2.0 * std::numbers::pi * 160.0 * t);
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk,
                         useExtKey ? (scL.data() + pos) : nullptr,
                         useExtKey ? (scR.data() + pos) : nullptr,
                         120.0);
        }

        std::vector<float> interleaved;
        interleaved.reserve (static_cast<size_t> (total * 2 + 1));
        for (int i = 0; i < total; ++i)
        {
            interleaved.push_back (l[static_cast<size_t> (i)]);
            interleaved.push_back (r[static_cast<size_t> (i)]);
        }
        interleaved.push_back (fx->gainReductionDb());
        return interleaved;
    }

    std::vector<float> traceGrBlocks (float makeupDb, float mixVal)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrGlue);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        fx->setParam (dsp::mrGlue::thresholdIndex, -18.0f);
        fx->setParam (dsp::mrGlue::ratioIndex, 1.0f);
        fx->setParam (dsp::mrGlue::attackIndex, 3.0f);
        fx->setParam (dsp::mrGlue::releaseIndex, 2.0f);
        fx->setParam (dsp::mrGlue::scHpfIndex, 60.0f);
        fx->setParam (dsp::mrGlue::makeupIndex, makeupDb);
        fx->setParam (dsp::mrGlue::mixIndex, mixVal);
        fx->reset();

        std::vector<float> grTrace;
        std::vector<float> l (256), r (256);
        for (int b = 0; b < 32; ++b)
        {
            const float amp = (b % 8 < 3) ? 0.75f : 0.08f;
            for (int i = 0; i < 256; ++i)
            {
                const double t = static_cast<double> (b * 256 + i) / 48000.0;
                l[static_cast<size_t> (i)] = amp * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * t));
                r[static_cast<size_t> (i)] = amp * static_cast<float> (std::cos (2.0 * std::numbers::pi * 440.0 * t));
            }
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            grTrace.push_back (fx->gainReductionDb());
        }
        return grTrace;
    }
}

TEST_CASE ("Mr Glue v5.1 meter scale, detector response math, and formatting invariants", "[ui][mrGlue][v51]")
{
    // Exact piecewise vertical meter mapping from y=140:
    // 0->0 (y=140), 1->30 (y=170), 2->60 (y=200), 4->120 (y=260), 6->142, 12->208 (y=348), 20->260 (y=400), >20 capped at 260
    CHECK (MrGlueView::meterDistancePx (0.0f)  == Approx (0.0f));
    CHECK (MrGlueView::meterDistancePx (1.0f)  == Approx (30.0f));
    CHECK (MrGlueView::meterDistancePx (2.0f)  == Approx (60.0f));
    CHECK (140.0f + MrGlueView::meterDistancePx (2.0f) == Approx (200.0f));
    CHECK (MrGlueView::meterDistancePx (4.0f)  == Approx (120.0f));
    CHECK (140.0f + MrGlueView::meterDistancePx (4.0f) == Approx (260.0f));
    CHECK (MrGlueView::meterDistancePx (6.0f)  == Approx (142.0f));
    CHECK (MrGlueView::meterDistancePx (12.0f) == Approx (208.0f));
    CHECK (140.0f + MrGlueView::meterDistancePx (12.0f) == Approx (348.0f));
    CHECK (MrGlueView::meterDistancePx (20.0f) == Approx (260.0f));
    CHECK (140.0f + MrGlueView::meterDistancePx (20.0f) == Approx (400.0f));
    CHECK (MrGlueView::meterDistancePx (25.0f) == Approx (260.0f));
    CHECK (MrGlueView::meterDistancePx (-3.0f) == Approx (0.0f));

    // Signed readout formatting: no -0.0 dB, retains signed reading past -20 dB, BYPASS when bypassed
    const auto minus = juce::String::fromUTF8 ("\xE2\x88\x92");
    CHECK (MrGlueView::formatGainReduction (0.0f, false) == "0.0 dB");
    CHECK (MrGlueView::formatGainReduction (-0.01f, false) == "0.0 dB");
    CHECK (MrGlueView::formatGainReduction (-2.0f, false) == minus + "2.0 dB");
    CHECK (MrGlueView::formatGainReduction (-7.0f, false) == minus + "7.0 dB");
    CHECK (MrGlueView::formatGainReduction (-25.0f, false) == minus + "25.0 dB");
    CHECK (MrGlueView::formatGainReduction (-8.4f, true) == "BYPASS");

    // Detector HPF response: flat 0 dB when Off (<= 20.5 Hz), ~ -3.0 dB at cutoff when active
    CHECK (MrGlueView::detectorResponseDb (10.0, 20.0, 48000.0) == Approx (0.0));
    CHECK (MrGlueView::detectorResponseDb (60.0, 20.5, 48000.0) == Approx (0.0));
    CHECK (MrGlueView::detectorResponseDb (60.0, 60.0, 48000.0) == Approx (-3.01).margin (0.1));
    CHECK (MrGlueView::detectorResponseDb (1000.0, 60.0, 48000.0) == Approx (0.0).margin (0.05));
    CHECK (MrGlueView::detectorResponseDb (20.0, 100.0, 48000.0) < -24.0);

    // Graph horizontal drag mapping: clamp(10 * 10^(2x), 20, 250)
    CHECK (MrGlueView::graphNormXToScHpfHz (0.0f) == Approx (20.0f));
    CHECK (MrGlueView::graphNormXToScHpfHz (0.5f) == Approx (100.0f).margin (0.1f));
    CHECK (MrGlueView::graphNormXToScHpfHz (1.0f) == Approx (250.0f));
}

TEST_CASE ("Mr Glue v5.1 interactions, graph drag, undo/redo, A/B, themes, scaling, 90 combos and parity capture",
           "[ui][mrGlue][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedScaleBefore = MrGlueView::loadDefaultScale();

    // 1. Seven-parameter contract verification
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrGlue);
    REQUIRE (specs.size() == 7u);
    CHECK (specs[0].id == std::string ("threshold"));
    CHECK (specs[1].id == std::string ("ratio"));
    CHECK (specs[2].id == std::string ("attack"));
    CHECK (specs[3].id == std::string ("release"));
    CHECK (specs[4].id == std::string ("scHpf"));
    CHECK (specs[5].id == std::string ("makeup"));
    CHECK (specs[6].id == std::string ("mix"));

    // 2. All 90 Ratio (3) x Attack (6) x Release (5) combinations execute cleanly & deterministically
    int combos = 0;
    for (int r = 0; r < 3; ++r)
        for (int a = 0; a < 6; ++a)
            for (int rel = 0; rel < 5; ++rel)
            {
                auto fx = dsp::createEffect (dsp::EffectType::mrGlue);
                fx->prepare (48000.0, 256);
                fx->setParam (dsp::mrGlue::thresholdIndex, -18.0f);
                fx->setParam (dsp::mrGlue::ratioIndex, static_cast<float> (r));
                fx->setParam (dsp::mrGlue::attackIndex, static_cast<float> (a));
                fx->setParam (dsp::mrGlue::releaseIndex, static_cast<float> (rel));
                fx->setParam (dsp::mrGlue::scHpfIndex, 60.0f);
                fx->setParam (dsp::mrGlue::makeupIndex, 2.0f);
                fx->setParam (dsp::mrGlue::mixIndex, 0.8f);
                fx->reset();

                std::vector<float> l (512, 0.5f), rv (512, 0.5f);
                fx->process (l.data(), rv.data(), 512, nullptr, nullptr, 120.0);
                REQUIRE (std::isfinite (l.back()));
                REQUIRE (std::isfinite (rv.back()));
                REQUIRE (fx->gainReductionDb() <= 0.0f);
                ++combos;
            }
    CHECK (combos == 90);

    // 3. Makeup & Mix MUST leave detector gainReductionDb() trace bit-identical
    const auto refTrace = traceGrBlocks (0.0f, 1.0f);
    for (const float mk : { 0.0f, 4.5f, 12.0f, 20.0f })
        for (const float mx : { 0.0f, 0.25f, 0.75f, 1.0f })
        {
            const auto t = traceGrBlocks (mk, mx);
            REQUIRE (t.size() == refTrace.size());
            for (size_t i = 0; i < t.size(); ++i)
                CHECK (t[i] == refTrace[i]);
        }

    // 4. Native MrGlueView interaction, undo/redo, graph drag, A/B, Controls drawer, Look & Zoom isolation
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 5)
        song.mixer.resize (5);
    song.mixer[1].name = "Kick";
    song.mixer[4].name = "Drum bus";
    const auto fxId = song.addEffect (1, "mrGlue");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrGlueView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (960, 508);

    CHECK (view.controlsDrawerParamCount() == 7);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // Direct value entry for all continuous & stepped parameters + Mix 0..1 storage + invalid rejection
    REQUIRE (view.commitValueText (dsp::mrGlue::thresholdIndex, "-22.0 dB"));
    REQUIRE (view.commitValueText (dsp::mrGlue::ratioIndex, "2:1"));
    REQUIRE (view.commitValueText (dsp::mrGlue::attackIndex, "3 ms"));
    REQUIRE (view.commitValueText (dsp::mrGlue::releaseIndex, "0.6 s"));
    REQUIRE (view.commitValueText (dsp::mrGlue::scHpfIndex, "Off"));
    REQUIRE (view.commitValueText (dsp::mrGlue::makeupIndex, "+2.5 dB"));
    REQUIRE (view.commitValueText (dsp::mrGlue::mixIndex, "75%"));
    CHECK_FALSE (view.commitValueText (dsp::mrGlue::thresholdIndex, "not-a-number"));

    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        CHECK (e->params.at ("threshold") == Approx (-22.0f));
        CHECK (e->params.at ("ratio") == Approx (0.0f));
        CHECK (e->params.at ("attack") == Approx (3.0f));
        CHECK (e->params.at ("release") == Approx (2.0f));
        CHECK (e->params.at ("scHpf") == Approx (20.0f));
        CHECK (e->params.at ("makeup") == Approx (2.5f));
        CHECK (e->params.at ("mix") == Approx (0.75f)); // stored as 0..1 wet fraction
    }

    // Undo / redo Mix edit (note: unedited defaults may be absent from e->params map)
    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };
    studio.undo();
    CHECK (paramOrDef ("mix", 1.0f) == Approx (1.0f));
    studio.redo();
    CHECK (paramOrDef ("mix", 1.0f) == Approx (0.75f));

    // Detector graph drag updates ONLY scHpf, supports Escape cancel & undo/redo
    view.beginGraphDrag();
    CHECK (view.isGraphDragging());
    view.updateGraphDrag (0.5f); // 100 Hz
    CHECK (studio.project().findEffect (fxId)->params.at ("scHpf") == Approx (100.0f).margin (0.2f));
    CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-22.0f));
    view.endGraphDrag (true); // Escape cancels back to 20 Hz!
    CHECK_FALSE (view.isGraphDragging());
    CHECK (studio.project().findEffect (fxId)->params.at ("scHpf") == Approx (20.0f));

    view.beginGraphDrag();
    view.updateGraphDrag (0.5f); // 100 Hz
    view.endGraphDrag (false);   // commit
    CHECK (studio.project().findEffect (fxId)->params.at ("scHpf") == Approx (100.0f).margin (0.2f));
    studio.undo();
    CHECK (studio.project().findEffect (fxId)->params.at ("scHpf") == Approx (20.0f));
    studio.redo();
    CHECK (studio.project().findEffect (fxId)->params.at ("scHpf") == Approx (100.0f).margin (0.2f));

    // A/B bank switching, copy, and restore
    view.selectBank (1);
    REQUIRE (view.commitValueText (dsp::mrGlue::thresholdIndex, "-8.0 dB"));
    view.selectBank (0);
    CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-22.0f));
    view.copyActiveBankToOther();
    view.selectBank (1);
    CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-22.0f));
    view.restoreActiveBankToPreset();
    CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-12.0f));

    // Look cycling across ALL 14 built-in Looks & Zoom 50%..200% must NEVER mutate any parameter!
    const auto paramsBeforeLooks = studio.project().findEffect (fxId)->params;
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }
    for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        CHECK (view.currentScale() == Approx (sc).margin (0.01f));
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 5000);
    }
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeLooks);

    // Default scale save/reset persistence
    MrGlueView::saveDefaultScale (1.25f);
    CHECK (MrGlueView::loadDefaultScale() == Approx (1.25f));
    MrGlueView::resetDefaultScale();
    CHECK (MrGlueView::loadDefaultScale() == Approx (1.0f));
    MrGlueView::saveDefaultScale (savedScaleBefore);

    // 5. Optional capture of audio, contract, and native MrGlueView snapshots matching both SVG panels + extra states
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRGLUE_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=mrGlue\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::mrGlue) ? 1 : 0) << "\n";
            auto fx = dsp::createEffect (dsp::EffectType::mrGlue);
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].choices != nullptr ? specs[i].choices : "") << "\n";
            }
        }

        // Deterministic audio capture while editor is OPEN
        {
            auto a1 = renderMrGlueDeterministic ({ -12.0f, 1.0f, 4.0f, 4.0f, 60.0f, 0.0f, 1.0f }, false);
            auto a2 = renderMrGlueDeterministic ({ -22.0f, 0.0f, 3.0f, 2.0f, 100.0f, 2.5f, 0.75f }, true);
            std::ofstream af (outDir / "audio_mrglue.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (a1.data()), static_cast<std::streamsize> (a1.size() * sizeof (float)));
            af.write (reinterpret_cast<const char*> (a2.data()), static_cast<std::streamsize> (a2.size() * sizeof (float)));
        }

        // Fresh view for exact SVG Panel 1 & Panel 2 poses
        Studio capStudio;
        auto& capSong = capStudio.project();
        if (capSong.mixer.size() < 5)
            capSong.mixer.resize (5);
        capSong.mixer[1].name = "Kick";
        capSong.mixer[4].name = "Drum bus";
        const auto capFxId = capSong.addEffect (1, "mrGlue");
        capStudio.changed();

        MrGlueView capView (capStudio, capFxId);
        capView.setLookAndFeel (&lnf);
        capView.setSize (960, 508);

        // Panel 1: Dusk Rose defaults + simulated -2.0 dB meter fixture
        applyLook ("dusk-rose");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        capView.setPreviewMeterDb (-2.0f);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "dusk-rose-960x508.png");

        // Extra states in Dusk Rose: over-range -25 dB, bypassed, and 50% compact size
        capView.setPreviewMeterDb (-25.0f);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "dusk-rose-overrange-25db.png");

        if (auto* e = capSong.findEffect (capFxId))
            e->bypassed = true;
        capStudio.changed();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "dusk-rose-bypassed.png");

        if (auto* e = capSong.findEffect (capFxId))
            e->bypassed = false;
        capStudio.changed();
        capView.setPreviewMeterDb (-2.0f);
        capView.setSize (480, 254);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "dusk-rose-50pct-480x254.png");
        capView.setSize (960, 508);

        // Panel 2: Afterglow -22 dB, 2:1, 3 ms, 0.6 s, 100 Hz, +2.5 dB, 75% Mix, external key Ch 4 Drum bus, Bank B, -7.0 dB fixture
        capView.selectBank (1);
        if (auto* e = capSong.findEffect (capFxId))
        {
            e->params["threshold"] = -22.0f;
            e->params["ratio"]     = 0.0f;
            e->params["attack"]    = 3.0f;
            e->params["release"]   = 2.0f;
            e->params["scHpf"]     = 100.0f;
            e->params["makeup"]    = 2.5f;
            e->params["mix"]       = 0.75f;
            e->sidechain           = 4;
        }
        capStudio.changed();
        applyLook ("afterglow");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        capView.setPreviewMeterDb (-7.0f);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "afterglow-960x508.png");

        // Porcelain light theme & High Contrast verification (HPF Off at 20 Hz on Porcelain)
        if (auto* e = capSong.findEffect (capFxId))
            e->params["scHpf"] = 20.0f;
        capStudio.changed();
        applyLook ("porcelain");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        capView.setPreviewMeterDb (-3.5f);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "porcelain-light-960x508.png");

        applyLook ("high-contrast");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        capView.setPreviewMeterDb (-4.0f);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "high-contrast-960x508.png");

        capView.clearPreviewMeterDb();
        applyLook ("studio-night");
        lnf.applyTokens();
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
