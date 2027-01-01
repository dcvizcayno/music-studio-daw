#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/EffectEditor.h>
#include <views/MrEchoDelayView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/Space.h>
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

    float paramOrDef (Studio& studio, model::Id fxId, int paramIdx)
    {
        const auto& sp = dsp::paramSpecs (dsp::EffectType::echoDelay)[static_cast<size_t> (paramIdx)];
        if (const auto* e = studio.project().findEffect (fxId))
            if (const auto it = e->params.find (sp.id); it != e->params.end())
                return it->second;
        return sp.defaultValue;
    }

    std::array<float, 17> defaultEchoValues()
    {
        std::array<float, 17> v {};
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        for (size_t i = 0; i < 17; ++i)
            v[i] = specs[i].defaultValue;
        return v;
    }

    std::vector<float> renderEchoParitySuite (double sr = 48000.0)
    {
        auto renderCase = [sr] (const std::vector<std::pair<int, float>>& overrides, double bpm, bool withSidechain)
        {
            auto fx = dsp::createEffect (dsp::EffectType::echoDelay);
            REQUIRE (fx != nullptr);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
            for (size_t i = 0; i < specs.size(); ++i)
                fx->setParam (static_cast<int> (i), specs[i].defaultValue);
            for (const auto& [idx, val] : overrides)
                fx->setParam (idx, val);
            fx->prepare (sr, 256);
            fx->reset();

            constexpr int frames = 24000;
            std::vector<float> l (frames, 0.0f), r (frames, 0.0f);
            std::vector<float> scL (frames, 0.0f), scR (frames, 0.0f);
            for (int i = 0; i < 4800; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                const float env = std::exp (-static_cast<float> (t) * 14.0f);
                l[static_cast<size_t> (i)] = env * 0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 440.0 * t));
                r[static_cast<size_t> (i)] = env * 0.45f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 554.37 * t));
            }
            if (withSidechain)
            {
                for (int i = 0; i < frames; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    scL[static_cast<size_t> (i)] = scR[static_cast<size_t> (i)] = 0.6f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 110.0 * t));
                }
            }
            for (int pos = 0; pos < frames; pos += 256)
            {
                const int n = std::min (256, frames - pos);
                fx->process (l.data() + pos, r.data() + pos, n,
                             withSidechain ? scL.data() + pos : nullptr,
                             withSidechain ? scR.data() + pos : nullptr,
                             bpm);
            }
            std::vector<float> out;
            out.reserve (frames * 2);
            for (int i = 0; i < frames; ++i)
            {
                out.push_back (l[static_cast<size_t> (i)]);
                out.push_back (r[static_cast<size_t> (i)]);
            }
            return out;
        };

        std::vector<float> all;
        const auto append = [&all] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };
        append (renderCase ({ { dsp::echo::modeIndex, 1.0f }, { dsp::echo::syncIndex, 1.0f }, { dsp::echo::beatsLeftIndex, 0.5f },
                              { dsp::echo::beatsRightIndex, 0.75f }, { dsp::echo::offsetRightIndex, 10.0f }, { dsp::echo::feedbackIndex, 0.3f },
                              { dsp::echo::mixIndex, 0.5f } }, 120.0, false));
        append (renderCase ({ { dsp::echo::modeIndex, 2.0f }, { dsp::echo::characterIndex, 2.0f }, { dsp::echo::syncIndex, 1.0f },
                              { dsp::echo::beatsLeftIndex, 0.5f }, { dsp::echo::beatsRightIndex, 0.75f }, { dsp::echo::offsetRightIndex, 10.0f },
                              { dsp::echo::feedbackIndex, 0.55f }, { dsp::echo::mixIndex, 0.6f } }, 136.0, false));
        append (renderCase ({ { dsp::echo::modeIndex, 3.0f }, { dsp::echo::syncIndex, 0.0f }, { dsp::echo::msLeftIndex, 14.0f },
                              { dsp::echo::msRightIndex, 26.0f }, { dsp::echo::feedbackIndex, 0.9f }, { dsp::echo::detuneIndex, 10.0f },
                              { dsp::echo::mixIndex, 0.75f } }, 120.0, false));
        append (renderCase ({ { dsp::echo::modeIndex, 1.0f }, { dsp::echo::duckIndex, -12.0f }, { dsp::echo::mixIndex, 1.0f } }, 120.0, true));
        return all;
    }
}

TEST_CASE ("Mr Echo Delay v5.1 timing, fan geometry, repeat plans (E01-E08) and PluginChrome IDs", "[ui][echoDelay]")
{
    // Verify PluginChrome::primaryParamIndices(echoDelay) uses ONLY real Echo IDs (zero time/tone/duckDepth fallback!)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
    REQUIRE (specs.size() == 17u);
    const auto primary = PluginChrome::primaryParamIndices (dsp::EffectType::echoDelay);
    REQUIRE (primary.size() == 6u);
    CHECK (specs[primary[0]].id == std::string ("character"));
    CHECK (specs[primary[1]].id == std::string ("mode"));
    CHECK (specs[primary[2]].id == std::string ("beatsLeft"));
    CHECK (specs[primary[3]].id == std::string ("beatsRight"));
    CHECK (specs[primary[4]].id == std::string ("feedback"));
    CHECK (specs[primary[5]].id == std::string ("mix"));

    // E01: Stereo, 120 BPM, both 1/8, zero offset -> 250 / 250 ms, aligned, symmetrical fan
    {
        auto v = defaultEchoValues();
        const auto t = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (t.leftMs == Approx (250.0));
        CHECK (t.rightMs == Approx (250.0));
        CHECK (t.scaleMs == Approx (250.0));
        CHECK (t.deltaMs == Approx (0.0));
        CHECK (t.leftAngleDeg == Approx (-79.07).margin (1e-3));
        CHECK (t.rightAngleDeg == Approx (79.07).margin (1e-3));
        CHECK (MrEchoDelayView::formatSpreadSummary (t).contains ("Aligned"));
    }

    // E02: Right dotted eighth + 10 ms -> 250 / 385 ms, R later by 135 ms, broader right fan
    {
        auto v = defaultEchoValues();
        v[dsp::echo::beatsRightIndex] = 0.75f;
        v[dsp::echo::offsetRightIndex] = 10.0f;
        const auto t = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (t.leftMs == Approx (250.0));
        CHECK (t.rightMs == Approx (385.0));
        CHECK (t.scaleMs == Approx (385.0));
        CHECK (t.deltaMs == Approx (135.0));
        CHECK (std::abs (t.rightAngleDeg) > std::abs (t.leftAngleDeg));
        CHECK (t.rightAngleDeg == Approx (79.07).margin (1e-3));
        CHECK (t.leftAngleDeg == Approx (-79.07 * 250.0 / 385.0).margin (1e-2));
        const auto sum = MrEchoDelayView::formatSpreadSummary (t);
        CHECK (sum.contains ("R later"));
        CHECK (sum.contains ("135 ms"));
    }

    // E03: Free L 95 ms, R 45 ms with stored offset +10 -> L later by 50 ms; offset ignored
    {
        auto v = defaultEchoValues();
        v[dsp::echo::syncIndex] = 0.0f;
        v[dsp::echo::msLeftIndex] = 95.0f;
        v[dsp::echo::msRightIndex] = 45.0f;
        v[dsp::echo::offsetRightIndex] = 10.0f;
        const auto t = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (t.leftMs == Approx (95.0));
        CHECK (t.rightMs == Approx (45.0));
        CHECK (t.deltaMs == Approx (-50.0));
        const auto sum = MrEchoDelayView::formatSpreadSummary (t);
        CHECK (sum.contains ("L later"));
        CHECK (sum.contains ("50 ms"));
    }

    // E04: Sync, R 1/64 at 120 BPM, offset -50 -> right time clamps to 1 ms, no negative coordinates
    {
        auto v = defaultEchoValues();
        v[dsp::echo::beatsRightIndex] = 0.0625f;
        v[dsp::echo::offsetRightIndex] = -50.0f;
        const auto t = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (t.rightMs == Approx (1.0));
        CHECK (t.rightAngleDeg > 0.0);
    }

    // E05: Changing Width from 100% to 0% in E02 leaves timing completely untouched
    {
        auto v = defaultEchoValues();
        v[dsp::echo::beatsRightIndex] = 0.75f;
        v[dsp::echo::offsetRightIndex] = 10.0f;
        const auto tWide = MrEchoDelayView::computeTiming (v, 120.0);
        v[dsp::echo::widthIndex] = 0.0f;
        const auto tMonoW = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (tMonoW.leftMs == Approx (tWide.leftMs));
        CHECK (tMonoW.rightMs == Approx (tWide.rightMs));
        CHECK (tMonoW.leftAngleDeg == Approx (tWide.leftAngleDeg));
        CHECK (tMonoW.rightAngleDeg == Approx (tWide.rightAngleDeg));
    }

    // E06: Mono and back from E02 -> effective 250 / 250 ms, stored R survives
    {
        auto v = defaultEchoValues();
        v[dsp::echo::beatsRightIndex] = 0.75f;
        v[dsp::echo::offsetRightIndex] = 10.0f;
        v[dsp::echo::modeIndex] = 0.0f; // Mono
        const auto tMono = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (tMono.leftMs == Approx (250.0));
        CHECK (tMono.rightMs == Approx (250.0));
        CHECK (tMono.deltaMs == Approx (0.0));
        v[dsp::echo::modeIndex] = 1.0f; // Back to Stereo
        const auto tBack = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (tBack.rightMs == Approx (385.0));
    }

    // E07: Ping-pong at E02 timing -> L 250, R 635, L 885, R 1270 ms, no phantom first R tap
    {
        auto v = defaultEchoValues();
        v[dsp::echo::modeIndex] = 2.0f;
        v[dsp::echo::beatsRightIndex] = 0.75f;
        v[dsp::echo::offsetRightIndex] = 10.0f;
        v[dsp::echo::feedbackIndex] = 0.5f;
        const auto t = MrEchoDelayView::computeTiming (v, 120.0);
        CHECK (MrEchoDelayView::formatSpreadSummary (t).contains ("R interval +135 ms"));
        const auto plan = MrEchoDelayView::computeRepeatPlan (t);
        REQUIRE (plan.size() >= 4u);
        CHECK (plan[0].channel == 0); CHECK (plan[0].timeMs == Approx (250.0));
        CHECK (plan[1].channel == 1); CHECK (plan[1].timeMs == Approx (635.0));
        CHECK (plan[2].channel == 0); CHECK (plan[2].timeMs == Approx (885.0));
        CHECK (plan[3].channel == 1); CHECK (plan[3].timeMs == Approx (1270.0));
    }

    // E08: Doubler 14 / 26 ms with feedback stored at 90% -> exactly 2 base markers, no repeating tail
    {
        auto v = defaultEchoValues();
        v[dsp::echo::modeIndex] = 3.0f;
        v[dsp::echo::syncIndex] = 0.0f;
        v[dsp::echo::msLeftIndex] = 14.0f;
        v[dsp::echo::msRightIndex] = 26.0f;
        v[dsp::echo::feedbackIndex] = 0.90f;
        const auto t = MrEchoDelayView::computeTiming (v, 120.0);
        const auto plan = MrEchoDelayView::computeRepeatPlan (t);
        REQUIRE (plan.size() == 2u);
        CHECK (plan[0].channel == 0); CHECK (plan[0].timeMs == Approx (14.0));
        CHECK (plan[1].channel == 1); CHECK (plan[1].timeMs == Approx (26.0));
    }

    // E09 Feedback boundaries: 0% -> single return per train; 95% -> capped at 12 per train
    {
        auto v = defaultEchoValues();
        v[dsp::echo::feedbackIndex] = 0.0f;
        const auto p0 = MrEchoDelayView::computeRepeatPlan (MrEchoDelayView::computeTiming (v, 120.0));
        REQUIRE (p0.size() == 2u); // 1 L + 1 R

        v[dsp::echo::feedbackIndex] = 0.95f;
        const auto p95 = MrEchoDelayView::computeRepeatPlan (MrEchoDelayView::computeTiming (v, 120.0));
        REQUIRE (p95.size() == 24u); // 12 L + 12 R
    }
}

TEST_CASE ("Mr Echo Delay v5.1 native UI interactions, modes, presets, ordinary Delay isolation & captures", "[ui][echoDelay]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    StudioLookAndFeel lnf;
    applyLook ("dusk-rose");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    song.bpm = 120.0;
    if (song.mixer.size() < 3)
        song.mixer.resize (3);
    song.mixer[1].name = "Kick";
    song.mixer[2].name = "Lead vocal";
    const auto echoId = song.addEffect (1, "echoDelay");
    const auto delayId = song.addEffect (1, "delay");
    REQUIRE (echoId != model::invalidId);
    REQUIRE (delayId != model::invalidId);
    studio.changed();

    MrEchoDelayView view (studio, echoId);
    view.setLookAndFeel (&lnf);
    view.sendLookAndFeelChange();
    view.setSize (960, 508);

    // Controls drawer exposes all 17 params
    CHECK (view.controlsDrawerParamCount() == 17);
    CHECK (view.primarySlotParamId (0) == "beatsLeft");
    CHECK (view.primarySlotParamId (1) == "beatsRight");
    CHECK (view.primarySlotParamId (2) == "feedback");
    CHECK (view.primarySlotParamId (3) == "mix");

    // Capture Panel 1 Target Match (Default aligned 250/250 ms, Dusk Rose) BEFORE editing
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRECHO_CAPTURE_DIR", "");
    const bool doCapture = capDirStr.isNotEmpty();
    const std::filesystem::path outDir (capDirStr.toStdString());
    if (doCapture)
    {
        std::filesystem::create_directories (outDir);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "actual-panel1-aligned.png");
    }

    // E02: Set R to 1/8 dot + 10 ms -> capture Panel 2 Target Match!
    CHECK (view.commitValueText (dsp::echo::beatsRightIndex, "1/8 dot"));
    CHECK (view.commitValueText (dsp::echo::offsetRightIndex, "+10 ms"));
    CHECK (view.currentTimingSnapshot().leftMs == Approx (250.0));
    CHECK (view.currentTimingSnapshot().rightMs == Approx (385.0));
    CHECK (view.currentTimingSnapshot().deltaMs == Approx (135.0));
    if (doCapture)
    {
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "actual-panel2-offset.png");
    }

    // E05: Width independent of timing
    CHECK (view.commitValueText (dsp::echo::widthIndex, "0%"));
    CHECK (paramOrDef (studio, echoId, dsp::echo::widthIndex) == Approx (0.0f));
    CHECK (view.currentTimingSnapshot().rightMs == Approx (385.0));
    studio.undo();
    CHECK (paramOrDef (studio, echoId, dsp::echo::widthIndex) == Approx (1.0f));

    // E06: Switch to Mono and back -> R survives untouched
    view.setModeChoice (0); // Mono
    CHECK (view.currentTimingSnapshot().rightMs == Approx (250.0));
    CHECK (view.primarySlotLabel (1).contains ("stored"));
    CHECK (paramOrDef (studio, echoId, dsp::echo::beatsRightIndex) == Approx (0.75f));
    CHECK (paramOrDef (studio, echoId, dsp::echo::offsetRightIndex) == Approx (10.0f));
    view.setModeChoice (1); // Stereo
    CHECK (view.currentTimingSnapshot().rightMs == Approx (385.0));

    // E08: Switch to Doubler -> Feedback slot rebinds to Detune while stored Feedback survives!
    CHECK (view.commitValueText (dsp::echo::feedbackIndex, "90%"));
    CHECK (paramOrDef (studio, echoId, dsp::echo::feedbackIndex) == Approx (0.90f));
    view.setModeChoice (3); // Doubler
    CHECK (view.primarySlotParamId (2) == "detune");
    CHECK (view.primarySlotLabel (2) == "Detune");
    CHECK (paramOrDef (studio, echoId, dsp::echo::feedbackIndex) == Approx (0.90f));
    CHECK (view.commitValueText (dsp::echo::detuneIndex, "14 ct"));
    CHECK (paramOrDef (studio, echoId, dsp::echo::detuneIndex) == Approx (14.0f));
    view.setModeChoice (1); // Back to Stereo -> Feedback restored!
    CHECK (view.primarySlotParamId (2) == "feedback");
    CHECK (paramOrDef (studio, echoId, dsp::echo::feedbackIndex) == Approx (0.90f));

    // Sync Off -> slots rebind to msLeft / msRight while beatsLeft/beatsRight/offsetRight survive!
    view.toggleSync();
    CHECK (view.primarySlotParamId (0) == "msLeft");
    CHECK (view.primarySlotParamId (1) == "msRight");
    CHECK (view.primarySlotLabel (0) == "Free L");
    CHECK (view.primarySlotLabel (1) == "Free R");
    CHECK (view.commitValueText (dsp::echo::msLeftIndex, "95 ms"));
    CHECK (view.commitValueText (dsp::echo::msRightIndex, "45 ms"));
    CHECK (view.currentTimingSnapshot().deltaMs == Approx (-50.0));
    CHECK (paramOrDef (studio, echoId, dsp::echo::beatsRightIndex) == Approx (0.75f));
    CHECK (paramOrDef (studio, echoId, dsp::echo::offsetRightIndex) == Approx (10.0f));
    view.toggleSync();
    CHECK (view.primarySlotParamId (0) == "beatsLeft");
    CHECK (view.currentTimingSnapshot().rightMs == Approx (385.0));

    // Tempo change follows live host BPM
    song.bpm = 150.0;
    studio.changed();
    CHECK (view.currentTimingSnapshot().leftMs == Approx (200.0));
    CHECK (view.currentTimingSnapshot().rightMs == Approx (310.0));
    song.bpm = 120.0;
    studio.changed();

    // E09: Visual play toggle does not alter audio params or preset state
    const float fbBefore = paramOrDef (studio, echoId, dsp::echo::feedbackIndex);
    view.toggleVisualPreviewPlay();
    CHECK (view.isVisualPreviewPlaying());
    view.toggleVisualPreviewPlay();
    CHECK_FALSE (view.isVisualPreviewPlaying());
    CHECK (paramOrDef (studio, echoId, dsp::echo::feedbackIndex) == Approx (fbBefore));

    // A/B & Restore & all 9 factory presets
    const auto& presets = dsp::builtInPresets (dsp::EffectType::echoDelay);
    REQUIRE (presets.size() == 10u);
    view.selectBank (1);
    CHECK (view.activeBankIndex() == 1);
    CHECK (view.commitValueText (dsp::echo::mixIndex, "66%"));
    view.selectBank (0);
    CHECK (view.activeBankIndex() == 0);
    view.copyActiveBankToOther();
    view.restoreActiveBankToPreset();

    // E10: All 14 factory Looks + 50%..200% zoom leave parameters untouched
    const float mixSnap = paramOrDef (studio, echoId, dsp::echo::mixIndex);
    for (const auto& [w, h] : std::array<std::pair<int, int>, 4> { { { 480, 254 }, { 960, 508 }, { 1440, 762 }, { 1920, 1016 } } })
    {
        view.setSize (w, h);
        CHECK (paramOrDef (studio, echoId, dsp::echo::mixIndex) == Approx (mixSnap));
    }
    view.setSize (960, 508);
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        CHECK (paramOrDef (studio, echoId, dsp::echo::mixIndex) == Approx (mixSnap));
    }

    // Export contract, deterministic audio parity, ordinary Delay isolation check, and extra QA states
    if (doCapture)
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::echoDelay);
        {
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            auto fx = dsp::createEffect (dsp::EffectType::echoDelay);
            cf << "effect=echoDelay\n";
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].logarithmic ? 1 : 0) << "|" << (specs[i].toggle ? 1 : 0)
                   << "|" << (specs[i].choices != nullptr ? specs[i].choices : "") << "\n";
            }
            cf << "presets=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::echoDelay, p);
                cf << p.id << "|" << p.name << "|" << p.group << "|" << (p.sendDb ? *p.sendDb : 999.0f)
                   << "|" << p.feedsInto << "|" << p.feedsIntoDb;
                for (float v : vals) cf << "|" << v;
                cf << "\n";
            }
            const auto& delaySpecs = dsp::paramSpecs (dsp::EffectType::delay);
            cf << "ordinaryDelayParams=" << delaySpecs.size() << "\n";
            for (size_t i = 0; i < delaySpecs.size(); ++i)
                cf << i << "|" << delaySpecs[i].id << "|" << delaySpecs[i].defaultValue << "\n";
        }

        const auto audio = renderEchoParitySuite (48000.0);
        {
            std::ofstream af (outDir / "audio_echo.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (audio.data()),
                      static_cast<std::streamsize> (audio.size() * sizeof (float)));
        }

        // Extra QA 1: Ping-pong mode (E07) in Dusk Rose
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        if (auto* e = studio.project().findEffect (echoId))
        {
            e->bypassed = false;
            e->params["mode"] = 2.0f;
            e->params["character"] = 2.0f;
            e->params["sync"] = 1.0f;
            e->params["beatsLeft"] = 0.5f;
            e->params["beatsRight"] = 0.75f;
            e->params["offsetRight"] = 10.0f;
            e->params["feedback"] = 0.50f;
            e->params["duck"] = -9.0f;
            e->params["mix"] = 0.45f;
        }
        studio.changed();
        view.setPreviewDuckingReductionDb (-4.2f);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-pingpong-ducking.png");

        // Extra QA 2: Doubler mode (E08)
        if (auto* e = studio.project().findEffect (echoId))
        {
            e->params["mode"] = 3.0f;
            e->params["sync"] = 0.0f;
            e->params["msLeft"] = 14.0f;
            e->params["msRight"] = 26.0f;
            e->params["detune"] = 12.0f;
        }
        studio.changed();
        view.setPreviewDuckingReductionDb (0.0f);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-doubler.png");

        // Extra QA 3: Paper Atelier light theme (Offset E02)
        applyLook ("paper-atelier");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        if (auto* e = studio.project().findEffect (echoId))
        {
            e->params["mode"] = 1.0f;
            e->params["sync"] = 1.0f;
            e->params["beatsLeft"] = 0.5f;
            e->params["beatsRight"] = 0.75f;
            e->params["offsetRight"] = 10.0f;
            e->params["feedback"] = 0.30f;
            e->params["duck"] = 0.0f;
            e->params["mix"] = 0.25f;
        }
        studio.changed();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-paper-atelier.png");

        // Extra QA 4: 50% compact zoom (480x254, Dusk Rose)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setSize (480, 254);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-zoom-50pct.png");
        view.setSize (960, 508);

        // Extra QA 5: Bypassed state
        if (auto* e = studio.project().findEffect (echoId))
            e->bypassed = true;
        studio.changed();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-bypassed.png");

        // Ordinary Delay regression check (must stay pixel-identical to untouched baseline!)
        EffectEditor delayEd (studio, delayId);
        delayEd.setLookAndFeel (&lnf);
        delayEd.sendLookAndFeelChange();
        delayEd.setSize (960, 508);
        savePng (delayEd.createComponentSnapshot (delayEd.getLocalBounds(), false),
                 outDir / "after-delay-ordinary.png");
        delayEd.setLookAndFeel (nullptr);
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
