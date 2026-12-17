#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/EffectEditor.h>
#include <views/MrLimiterView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/model/Project.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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

    float paramOrDef (Studio& studio, model::Id fxId, int idx)
    {
        const auto& sp = dsp::paramSpecs (dsp::EffectType::limiter)[static_cast<size_t> (idx)];
        if (const auto* e = studio.project().findEffect (fxId))
            if (const auto it = e->params.find (sp.id); it != e->params.end())
                return it->second;
        return sp.defaultValue;
    }

    std::vector<float> renderLimiterDeterministic (const std::array<float, 3>& p, double sr = 48000.0, int mode = 0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::limiter);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (int i = 0; i < 3; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 9600;
        std::vector<float> l (total), r (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            if (mode == 0)
            {
                const int phase = i % 2400;
                const float env = phase < 320 ? 1.45f * std::exp (-static_cast<float> (phase) / 140.0f) : 0.18f;
                l[static_cast<size_t> (i)] = env * std::sin (2.0 * std::numbers::pi * 180.0 * t);
                r[static_cast<size_t> (i)] = env * std::cos (2.0 * std::numbers::pi * 220.0 * t);
            }
            else if (mode == 1)
            {
                l[static_cast<size_t> (i)] = 0.95f * std::sin (2.0 * std::numbers::pi * 440.0 * t);
                r[static_cast<size_t> (i)] = 0.95f * std::cos (2.0 * std::numbers::pi * 440.0 * t);
            }
            else
            {
                l[static_cast<size_t> (i)] = 0.0f;
                r[static_cast<size_t> (i)] = 0.0f;
            }
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 2));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (fx->gainReductionDb());
        out.push_back (static_cast<float> (fx->latencySamples()));
        return out;
    }

    // Feed REAL processed Limiter blocks (no fake curve!) into MrLimiterView's observed history
    void feedRealLimiterTelemetry (MrLimiterView& view, float ceilingDb, float gainDb, float releaseMs, double sr = 48000.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::limiter);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 512);
        fx->setParam (0, ceilingDb);
        fx->setParam (1, gainDb);
        fx->setParam (2, releaseMs);
        fx->reset();

        view.clearHistory();
        constexpr int totalSamples = 48000 * 4 + 1600; // end on active transient so live GR meter shows active reduction
        constexpr int stepSamples = 1600;       // 30 Hz observation blocks
        std::vector<float> l (stepSamples), r (stepSamples);
        for (int pos = 0; pos < totalSamples; pos += stepSamples)
        {
            for (int i = 0; i < stepSamples; ++i)
            {
                const int sIdx = pos + i;
                const double t = static_cast<double> (sIdx) / sr;
                const int hitPhase = sIdx % 24000; // transient every 0.5 s
                const float env = hitPhase < 2200 ? 1.35f * std::exp (-static_cast<float> (hitPhase) / 1400.0f) : 0.14f;
                l[static_cast<size_t> (i)] = env * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t));
                r[static_cast<size_t> (i)] = env * static_cast<float> (std::cos (2.0 * std::numbers::pi * 277.18 * t));
            }
            fx->process (l.data(), r.data(), stepSamples, nullptr, nullptr, 120.0);
            view.pushObservedReductionSample (static_cast<double> (pos + stepSamples) / sr, fx->gainReductionDb(), true);
        }
    }
}

TEST_CASE ("Mr Limiter v5.1 contract, static curve, release independence and latency (LIM-01..LIM-06)", "[ui][mrLimiter]")
{
    const auto& specs = dsp::paramSpecs (dsp::EffectType::limiter);
    REQUIRE (specs.size() == 3u);
    CHECK (specs[0].id == std::string ("ceiling"));
    CHECK (specs[0].min == Approx (-12.0f)); CHECK (specs[0].max == Approx (0.0f)); CHECK (specs[0].defaultValue == Approx (-1.0f));
    CHECK (specs[1].id == std::string ("gain"));
    CHECK (specs[1].min == Approx (0.0f));   CHECK (specs[1].max == Approx (24.0f)); CHECK (specs[1].defaultValue == Approx (0.0f));
    CHECK (specs[2].id == std::string ("release"));
    CHECK (specs[2].min == Approx (1.0f));   CHECK (specs[2].max == Approx (500.0f)); CHECK (specs[2].defaultValue == Approx (60.0f));
    CHECK (specs[2].logarithmic);

    // Reported latency from actual processor (87 samples at 48 kHz)
    {
        auto fx = dsp::createEffect (dsp::EffectType::limiter);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        CHECK (fx->latencySamples() == 87);
    }

    // LIM-06: Static curve output = min(ceiling, input + gain); independent of Release
    CHECK (MrLimiterView::evaluateStaticTransferDb (-24.0, -1.0, 0.0) == Approx (-24.0));
    CHECK (MrLimiterView::evaluateStaticTransferDb (  6.0, -1.0, 0.0) == Approx (-1.0));
    CHECK (MrLimiterView::evaluateStaticTransferDb (-10.0, -2.0, 12.0) == Approx (-2.0));
    CHECK (MrLimiterView::evaluateStaticTransferDb (-20.0, -2.0, 12.0) == Approx (-8.0));

    // Formatting preserves '+' on positive Input and signed dB
    CHECK (MrLimiterView::formatParamReadout (0, -1.0).endsWith ("1.0 dB"));
    CHECK (MrLimiterView::formatParamReadout (1, 0.0) == "0.0 dB");
    CHECK (MrLimiterView::formatParamReadout (1, 6.5) == "+6.5 dB");
    CHECK (MrLimiterView::formatParamReadout (2, 60.0) == "60 ms");

    // 40 factory presets intact
    const auto& presets = dsp::builtInPresets (dsp::EffectType::limiter);
    REQUIRE (presets.size() == 40u);
}

TEST_CASE ("Mr Limiter v5.1 native UI views, Freeze, inspection, undo, themes, siblings & captures (LIM-02..LIM-09)", "[ui][mrLimiter]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    StudioLookAndFeel lnf;
    applyLook ("dusk-rose");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    const auto limId   = song.addEffect (0, "limiter");
    const auto compId  = song.addEffect (1, "compressor");
    const auto gateId  = song.addEffect (1, "gate");
    const auto deEssId = song.addEffect (1, "deEsser");
    REQUIRE (limId != model::invalidId);
    studio.changed();

    MrLimiterView view (studio, limId);
    view.setLookAndFeel (&lnf);
    view.sendLookAndFeelChange();
    view.setSize (960, 508);

    CHECK (view.controlsDrawerParamCount() == 3);
    CHECK (view.reportedLatencySamples() == 87);
    CHECK (view.viewMode() == MrLimiterView::ViewMode::history);
    CHECK (view.windowSeconds() == 4);
    CHECK_FALSE (view.isFrozen());

    // View switch, span switch, Freeze and inspection NEVER dirty preset or mutate parameters!
    const auto presetBefore = view.currentPresetLabel();
    view.setViewMode (MrLimiterView::ViewMode::curve);
    CHECK (view.viewMode() == MrLimiterView::ViewMode::curve);
    view.setViewMode (MrLimiterView::ViewMode::history);
    view.setWindowSeconds (2);
    CHECK (view.windowSeconds() == 2);
    view.setWindowSeconds (8);
    CHECK (view.windowSeconds() == 8);
    view.setWindowSeconds (4);
    CHECK (view.currentPresetLabel() == presetBefore);

    // LIM-05 & LIM-06: Feed real processed Limiter GR telemetry; verify Freeze holds snapshot while live updates continue
    feedRealLimiterTelemetry (view, -1.0f, 3.0f, 60.0f, 48000.0);
    const float maxQuick = view.observedWindowMaxReductionDb();
    CHECK (maxQuick < -1.0f);

    view.setFrozen (true);
    CHECK (view.isFrozen());
    const float frozenMax = view.observedWindowMaxReductionDb();
    view.pushObservedReductionSample (4.2, -14.5f, true); // live updates while frozen must not alter frozen snapshot
    CHECK (view.observedWindowMaxReductionDb() == Approx (frozenMax));
    view.setFrozen (false);
    CHECK (view.observedWindowMaxReductionDb() <= -14.0f);

    // Inspection probe + clear
    view.setInspectNormX (0.5f);
    CHECK (view.inspectNormX() == Approx (0.5f));
    view.setInspectNormX (-1.0f);
    CHECK (view.inspectNormX() < 0.0f);

    // LIM-03: Numeric entry, bounds clamping, invalid rejection, single undo
    CHECK (view.commitValueText (0, "-2.5 dB"));
    CHECK (paramOrDef (studio, limId, 0) == Approx (-2.5f));
    CHECK (view.commitValueText (1, "+6.0 dB"));
    CHECK (paramOrDef (studio, limId, 1) == Approx (6.0f));
    CHECK (view.commitValueText (2, "120 ms"));
    CHECK (paramOrDef (studio, limId, 2) == Approx (120.0f));
    CHECK_FALSE (view.commitValueText (2, "bogus"));
    CHECK (paramOrDef (studio, limId, 2) == Approx (120.0f));
    studio.undo();
    CHECK (paramOrDef (studio, limId, 2) == Approx (60.0f));

    // LIM-04: A/B compare, directional copy, active-bank restore preserves opposite bank & outer bypass
    view.selectBank (1);
    CHECK (view.activeBankIndex() == 1);
    CHECK (view.commitValueText (1, "+10.0 dB"));
    view.selectBank (0);
    CHECK (view.activeBankIndex() == 0);
    CHECK (paramOrDef (studio, limId, 1) == Approx (6.0f));
    view.copyActiveBankToOther();
    if (auto* e = studio.project().findEffect (limId)) e->bypassed = true;
    studio.changed();
    view.restoreActiveBankToPreset();
    CHECK (studio.project().findEffect (limId)->bypassed == true);
    if (auto* e = studio.project().findEffect (limId)) e->bypassed = false;
    studio.changed();

    // LIM-08: 14 factory Looks & 50%..200% zoom leave params untouched
    const float ceilSnap = paramOrDef (studio, limId, 0);
    for (const auto& [w, h] : std::array<std::pair<int, int>, 4> { { { 480, 254 }, { 960, 508 }, { 1440, 762 }, { 1920, 1016 } } })
    {
        view.setSize (w, h);
        CHECK (paramOrDef (studio, limId, 0) == Approx (ceilSnap));
    }
    view.setSize (960, 508);
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        CHECK (paramOrDef (studio, limId, 0) == Approx (ceilSnap));
    }

    // Export contract, audio parity, visual QA captures & shared sibling isolation checks
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRLIMITER_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        const auto& specs = dsp::paramSpecs (dsp::EffectType::limiter);
        const auto& presets = dsp::builtInPresets (dsp::EffectType::limiter);
        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=limiter\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::limiter) ? 1 : 0) << "\n";
            auto fx = dsp::createEffect (dsp::EffectType::limiter);
            fx->prepare (48000.0, 256); cf << "latency48k=" << fx->latencySamples() << "\n";
            fx->prepare (44100.0, 256); cf << "latency44k1=" << fx->latencySamples() << "\n";
            fx->prepare (96000.0, 256); cf << "latency96k=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].logarithmic ? 1 : 0) << "\n";
            cf << "presets=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::limiter, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals) cf << "|" << v;
                cf << "\n";
            }
        }

        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };
        append (renderLimiterDeterministic ({ -1.0f, 0.0f,  60.0f }, 48000.0, 0));
        append (renderLimiterDeterministic ({ -1.0f, 6.0f,  35.0f }, 48000.0, 0));
        append (renderLimiterDeterministic ({ -1.0f, 6.0f, 400.0f }, 48000.0, 0));
        append (renderLimiterDeterministic ({ -3.0f, 9.0f,  80.0f }, 48000.0, 1));
        append (renderLimiterDeterministic ({ -1.0f, 6.0f,  60.0f }, 48000.0, 2));
        append (renderLimiterDeterministic ({ -12.0f, 24.0f, 1.0f }, 48000.0, 0));
        {
            std::ofstream af (outDir / "audio_mrlimiter.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (allAudio.data()),
                      static_cast<std::streamsize> (allAudio.size() * sizeof (float)));
        }

        // Panel 1 Target Match: History (Dusk Rose, Default Clean with real processed Limiter GR!)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        if (auto* e = studio.project().findEffect (limId))
        {
            e->bypassed = false;
            e->params["ceiling"] = -1.0f;
            e->params["gain"]    = 0.0f;
            e->params["release"] = 60.0f;
        }
        studio.changed();
        view.setViewMode (MrLimiterView::ViewMode::history);
        view.setWindowSeconds (4);
        view.setFrozen (false);
        feedRealLimiterTelemetry (view, -1.0f, 0.0f, 60.0f, 48000.0);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "actual-panel1-history.png");

        // Panel 2 Target Match: Curve (Dusk Rose, Default Clean)
        view.setViewMode (MrLimiterView::ViewMode::curve);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "actual-panel2-curve.png");

        // Extra QA 1: Frozen + Inspection probe active
        view.setViewMode (MrLimiterView::ViewMode::history);
        view.setFrozen (true);
        view.setInspectNormX (0.52f);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-frozen-inspect.png");
        view.setInspectNormX (-1.0f);
        view.setFrozen (false);

        // Extra QA 2: Paper Atelier light theme
        applyLook ("paper-atelier");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-paper-atelier.png");

        // Extra QA 3: 50% zoom (480x254, Dusk Rose)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setSize (480, 254);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-zoom-50pct.png");
        view.setSize (960, 508);

        // Extra QA 4: Bypassed state
        if (auto* e = studio.project().findEffect (limId)) e->bypassed = true;
        studio.changed();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-bypassed.png");
        if (auto* e = studio.project().findEffect (limId)) e->bypassed = false;
        studio.changed();

        // Shared dynamics siblings must remain pixel-identical to untouched baseline!
        auto captureSibling = [&] (model::Id id, const char* filename)
        {
            EffectEditor ed (studio, id);
            ed.setLookAndFeel (&lnf);
            ed.setSize (960, 508);
            ed.sendLookAndFeelChange();
            const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
            savePng (snap, outDir / filename);
            ed.setLookAndFeel (nullptr);
        };
        captureSibling (compId,  "shared-compressor.png");
        captureSibling (gateId,  "shared-gate.png");
        captureSibling (deEssId, "shared-deesser.png");
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
