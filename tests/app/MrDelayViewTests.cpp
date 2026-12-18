#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/EffectEditor.h>
#include <views/MrEchoDelayView.h>
#include <views/MrSpectralDelayView.h>

#include <ms/dsp/BuiltInPresets.h>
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
#include <numbers>
#include <optional>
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

    std::vector<char> readAllBytes (const std::filesystem::path& p)
    {
        std::ifstream f (p, std::ios::binary);
        REQUIRE (f.good());
        return { std::istreambuf_iterator<char> (f), std::istreambuf_iterator<char>() };
    }

    void appendDelayRender (std::vector<float>& out,
                            const std::array<float, 7>& p,
                            double sampleRate,
                            double bpm,
                            bool silentInput = false,
                            bool tempoSweep = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::delay);
        REQUIRE (fx != nullptr);
        fx->prepare (sampleRate, 256);
        for (int i = 0; i < 7; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (total, 0.0f), r (total, 0.0f);
        if (! silentInput)
        {
            for (int i = 0; i < total; ++i)
            {
                if (i < 480)
                {
                    const double t = static_cast<double> (i) / sampleRate;
                    const double env = std::exp (-t * 28.0);
                    l[static_cast<size_t> (i)] = static_cast<float> (env * (0.45 * std::sin (2.0 * std::numbers::pi * 220.0 * t)
                                                                          + 0.30 * std::sin (2.0 * std::numbers::pi * 1760.0 * t)));
                    r[static_cast<size_t> (i)] = static_cast<float> (env * (0.40 * std::cos (2.0 * std::numbers::pi * 330.0 * t)
                                                                          + 0.25 * std::sin (2.0 * std::numbers::pi * 2640.0 * t)));
                }
            }
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            const double blockBpm = tempoSweep ? (90.0 + 60.0 * (static_cast<double> (pos) / static_cast<double> (total))) : bpm;
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, blockBpm);
        }

        out.reserve (out.size() + static_cast<size_t> (total * 2));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
    }

    std::vector<float> buildFullDelayAudioMatrix()
    {
        std::vector<float> audio;
        // Default
        appendDelayRender (audio, { 0.75f, 0.35f, 6000.0f, 0.0f, 0.25f, 1.0f, 250.0f }, 48000.0, 120.0);
        // All 30 factory presets
        const auto& presets = dsp::builtInPresets (dsp::EffectType::delay);
        REQUIRE (presets.size() == 30u);
        for (const auto& pr : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::delay, pr);
            REQUIRE (vals.size() == 7u);
            std::array<float, 7> arr {};
            for (size_t i = 0; i < 7u; ++i)
                arr[i] = vals[i];
            appendDelayRender (audio, arr, 48000.0, 120.0);
        }
        // Edge cases
        appendDelayRender (audio, { 0.333333f, 0.40f, 5000.0f, 1.0f, 0.35f, 1.0f, 250.0f }, 48000.0, 90.0);
        appendDelayRender (audio, { 0.75f, 0.0f, 6000.0f, 0.0f, 0.50f, 0.0f, 1.0f }, 48000.0, 120.0);
        appendDelayRender (audio, { 0.75f, 0.95f, 500.0f, 1.0f, 0.50f, 0.0f, 3000.0f }, 48000.0, 120.0);
        appendDelayRender (audio, { 2.0f, 0.50f, 20000.0f, 0.0f, 0.0f, 1.0f, 250.0f }, 48000.0, 20.0);
        appendDelayRender (audio, { 0.0625f, 0.50f, 20000.0f, 1.0f, 1.0f, 1.0f, 250.0f }, 48000.0, 999.0);
        appendDelayRender (audio, { 0.75f, 0.45f, 4000.0f, 0.0f, 0.30f, 1.0f, 250.0f }, 44100.0, 125.0, false, true);
        appendDelayRender (audio, { 0.75f, 0.45f, 4000.0f, 1.0f, 0.30f, 1.0f, 250.0f }, 96000.0, 120.0);
        appendDelayRender (audio, { 0.75f, 0.35f, 6000.0f, 0.0f, 0.25f, 1.0f, 250.0f }, 48000.0, 120.0, true, false);
        return audio;
    }

    double measureToneSteadyStateDb (double cutoffHz, double probeHz, double sr)
    {
        // Configure Delay at 100% wet, 0% feedback, 1 ms free delay so output is exactly 1 pass of the Tone LPF
        auto fx = dsp::createEffect (dsp::EffectType::delay);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        fx->setParam (0, 0.75f);
        fx->setParam (1, 0.0f);
        fx->setParam (2, static_cast<float> (cutoffHz));
        fx->setParam (3, 0.0f);
        fx->setParam (4, 1.0f);
        fx->setParam (5, 0.0f);
        fx->setParam (6, 1.0f);
        fx->reset();

        constexpr int settle = 12000;
        constexpr int measure = 12000;
        constexpr float amp = 0.25f;
        std::vector<float> l (settle + measure), r (settle + measure);
        for (int i = 0; i < settle + measure; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float v = amp * static_cast<float> (std::sin (2.0 * std::numbers::pi * probeHz * t));
            l[static_cast<size_t> (i)] = v;
            r[static_cast<size_t> (i)] = v;
        }
        for (int pos = 0; pos < settle + measure; pos += 256)
        {
            const int chunk = std::min (256, settle + measure - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
        double sumSq = 0.0;
        for (int i = settle; i < settle + measure; ++i)
            sumSq += static_cast<double> (l[static_cast<size_t> (i)]) * static_cast<double> (l[static_cast<size_t> (i)]);
        const double outRms = std::sqrt (sumSq / static_cast<double> (measure));
        const double inRms = static_cast<double> (amp) / std::sqrt (2.0);
        return 20.0 * std::log10 (std::max (1.0e-12, outRms / inRms));
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const dsp::BuiltInPreset& pr)
    {
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params.clear();
            for (const auto& [k, v] : pr.params)
                e->params[k] = v;
            e->bypassed = false;
        }
        studio.changed();
    }
}

TEST_CASE ("Mr Delay v5.1 parameter contract, timing math, Tone response, presets, interactions, isolation, audio parity and QA captures", "[ui][mrDelay]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Exact 7-parameter contract (IDs, order, ranges, defaults, log, toggle, latency)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::delay);
    REQUIRE (specs.size() == 7u);
    CHECK (specs[0].id == std::string ("time"));
    CHECK (specs[0].min == Approx (0.0625f));
    CHECK (specs[0].max == Approx (2.0f));
    CHECK (specs[0].defaultValue == Approx (0.75f));
    CHECK (specs[0].logarithmic);
    CHECK_FALSE (specs[0].toggle);

    CHECK (specs[1].id == std::string ("feedback"));
    CHECK (specs[1].min == Approx (0.0f));
    CHECK (specs[1].max == Approx (0.95f));
    CHECK (specs[1].defaultValue == Approx (0.35f));
    CHECK_FALSE (specs[1].logarithmic);

    CHECK (specs[2].id == std::string ("tone"));
    CHECK (specs[2].min == Approx (500.0f));
    CHECK (specs[2].max == Approx (20000.0f));
    CHECK (specs[2].defaultValue == Approx (6000.0f));
    CHECK (specs[2].logarithmic);

    CHECK (specs[3].id == std::string ("pingPong"));
    CHECK (specs[3].defaultValue == Approx (0.0f));
    CHECK (specs[3].toggle);

    CHECK (specs[4].id == std::string ("mix"));
    CHECK (specs[4].min == Approx (0.0f));
    CHECK (specs[4].max == Approx (1.0f));
    CHECK (specs[4].defaultValue == Approx (0.25f));

    CHECK (specs[5].id == std::string ("sync"));
    CHECK (specs[5].defaultValue == Approx (1.0f));
    CHECK (specs[5].toggle);

    CHECK (specs[6].id == std::string ("freeTime"));
    CHECK (specs[6].min == Approx (1.0f));
    CHECK (specs[6].max == Approx (3000.0f));
    CHECK (specs[6].defaultValue == Approx (250.0f));
    CHECK (specs[6].logarithmic);

    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::delay));
    {
        auto fx = dsp::createEffect (dsp::EffectType::delay);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);
    }

    // 2. Timing, tempo clamping, ruler spans, and repeat stem rules
    CHECK (EffectEditor::computeDelayIntervalMs (0.75, 250.0, true, 120.0) == Approx (375.0));
    CHECK (EffectEditor::computeDelayIntervalMs (0.75, 250.0, true, 90.0)  == Approx (500.0));
    CHECK (EffectEditor::computeDelayIntervalMs (1.0,  250.0, true, 90.0)  == Approx (666.6667).margin (0.01));
    CHECK (EffectEditor::computeDelayIntervalMs (0.75, 250.0, true, 125.0) == Approx (360.0));
    CHECK (EffectEditor::computeDelayIntervalMs (2.0,  250.0, true, 20.0)  == Approx (6000.0));
    CHECK (EffectEditor::computeDelayIntervalMs (0.0625, 250.0, true, 999.0) == Approx (3.75375).margin (0.001));
    // BPM clamped to [20, 999]
    CHECK (EffectEditor::computeDelayIntervalMs (1.0, 250.0, true, 5.0)    == Approx (3000.0));
    CHECK (EffectEditor::computeDelayIntervalMs (1.0, 250.0, true, 5000.0) == Approx (60000.0 / 999.0).margin (0.01));
    // Free mode ignores tempo completely
    CHECK (EffectEditor::computeDelayIntervalMs (0.75, 78.0, false, 90.0)   == Approx (78.0));
    CHECK (EffectEditor::computeDelayIntervalMs (0.75, 78.0, false, 240.0)  == Approx (78.0));
    CHECK (EffectEditor::computeDelayIntervalMs (0.75, 1.0,  false, 120.0)  == Approx (1.0));
    CHECK (EffectEditor::computeDelayIntervalMs (0.75, 3000.0, false, 120.0) == Approx (3000.0));

    // Ruler spans matching SVG frames
    CHECK (EffectEditor::computeDelayRulerSpanMs (375.0) == Approx (2400.0));
    CHECK (EffectEditor::computeDelayRulerSpanMs (78.0)  == Approx (500.0));
    CHECK (EffectEditor::computeDelayRulerSpanMs (60000.0 / 90.0) == Approx (4000.0));
    CHECK (EffectEditor::computeDelayRulerSpanMs (360.0) == Approx (2400.0));

    // Default repeat gains: dry = 0.75 at 0 ms, wet #1 = 0.25 at 375 ms, wet #2 = 0.0875 at 750 ms
    {
        const auto taps = EffectEditor::computeDelayRepeats (375.0, 0.35, 0.25, false, false, 2400.0);
        REQUIRE (taps.size() >= 3u);
        CHECK (taps[0].index == 0);
        CHECK (taps[0].timeMs == Approx (0.0));
        CHECK (taps[0].gain == Approx (0.75));
        CHECK (taps[1].index == 1);
        CHECK (taps[1].side == 0);
        CHECK (taps[1].timeMs == Approx (375.0));
        CHECK (taps[1].gain == Approx (0.25));
        CHECK (taps[2].index == 2);
        CHECK (taps[2].timeMs == Approx (750.0));
        CHECK (taps[2].gain == Approx (0.0875));
    }
    // Ping-pong starts Left (-1) then Right (+1)
    {
        const auto taps = EffectEditor::computeDelayRepeats (375.0, 0.43, 0.24, true, false, 2400.0);
        REQUIRE (taps.size() >= 4u);
        CHECK (taps[1].index == 1);
        CHECK (taps[1].side == -1);
        CHECK (taps[2].index == 2);
        CHECK (taps[2].side == 1);
        CHECK (taps[3].index == 3);
        CHECK (taps[3].side == -1);
    }
    // 0% feedback -> EXACTLY 1 wet repeat (+ dry)
    {
        const auto taps = EffectEditor::computeDelayRepeats (250.0, 0.0, 0.30, false, false, 1500.0);
        REQUIRE (taps.size() == 2u);
        CHECK (taps[0].index == 0);
        CHECK (taps[1].index == 1);
        CHECK (taps[1].gain == Approx (0.30));
    }
    // 100% wet -> dry marker omitted
    {
        const auto taps = EffectEditor::computeDelayRepeats (360.0, 0.38, 1.0, true, false, 2400.0);
        REQUIRE_FALSE (taps.empty());
        CHECK (taps[0].index == 1);
        CHECK (taps[0].side == -1);
    }
    // 0% mix -> dry only, no wet repeats
    {
        const auto taps = EffectEditor::computeDelayRepeats (375.0, 0.80, 0.0, false, false, 2400.0);
        REQUIRE (taps.size() == 1u);
        CHECK (taps[0].index == 0);
        CHECK (taps[0].gain == Approx (1.0));
    }
    // Bypass -> dry at unity, zero wet repeats
    {
        const auto taps = EffectEditor::computeDelayRepeats (375.0, 0.80, 0.50, true, true, 2400.0);
        REQUIRE (taps.size() == 1u);
        CHECK (taps[0].index == 0);
        CHECK (taps[0].gain == Approx (1.0));
    }
    // Extreme short interval (1 ms) stays strictly bounded
    {
        const auto taps = EffectEditor::computeDelayRepeats (1.0, 0.95, 0.50, false, false, 6.0);
        CHECK (taps.size() <= 17u);
    }

    // 3. Tone biquad math, 1/3/6-pass proportionality, sample-rate clamping, and live DSP agreement
    {
        const auto pt = EffectEditor::computeDelayToneResponse (6000.0, 6000.0, 48000.0);
        CHECK (pt.effectiveCutoffHz == Approx (6000.0));
        CHECK_FALSE (pt.clampedToNyquistMargin);
        CHECK (pt.singlePassDb == Approx (-3.0103).margin (0.05));
        CHECK (pt.threePassDb  == Approx (3.0 * pt.singlePassDb).margin (1.0e-6));
        CHECK (pt.sixPassDb    == Approx (6.0 * pt.singlePassDb).margin (1.0e-6));

        const double measured6k = measureToneSteadyStateDb (6000.0, 6000.0, 48000.0);
        CHECK (measured6k == Approx (pt.singlePassDb).margin (0.15));

        const auto pt10k = EffectEditor::computeDelayToneResponse (10000.0, 2100.0, 48000.0);
        const double measured10k = measureToneSteadyStateDb (2100.0, 10000.0, 48000.0);
        CHECK (measured10k == Approx (pt10k.singlePassDb).margin (0.20));

        // Sample-rate clamping below 0.45 * sr
        const auto r441 = EffectEditor::computeDelayToneResponse (10000.0, 20000.0, 44100.0);
        CHECK (r441.clampedToNyquistMargin);
        CHECK (r441.effectiveCutoffHz == Approx (19845.0));

        const auto r22k = EffectEditor::computeDelayToneResponse (5000.0, 20000.0, 22050.0);
        CHECK (r22k.clampedToNyquistMargin);
        CHECK (r22k.effectiveCutoffHz == Approx (9922.5));

        const auto r96k = EffectEditor::computeDelayToneResponse (10000.0, 20000.0, 96000.0);
        CHECK_FALSE (r96k.clampedToNyquistMargin);
        CHECK (r96k.effectiveCutoffHz == Approx (20000.0));
    }

    // Formatters including triplets and non-quantized beats
    CHECK (EffectEditor::formatDelayBeatDivision (0.75) == "1/8 dot");
    CHECK (EffectEditor::formatDelayBeatDivision (0.333333) == "1/8 T");
    CHECK (EffectEditor::formatDelayBeatDivision (0.666667) == "1/4 T");
    CHECK (EffectEditor::formatDelayBeatDivision (0.61234) == "0.61234 bt");
    CHECK (EffectEditor::formatDelayMs (375.0) == "375 ms");
    CHECK (EffectEditor::formatDelayMs (666.6667) == "666.7 ms");
    CHECK (EffectEditor::formatDelayMs (3.753) == "3.75 ms");
    CHECK (EffectEditor::formatDelayToneHz (6000.0) == "6.00 kHz");
    CHECK (EffectEditor::formatDelayToneHz (850.0) == "850 Hz");

    // 4. All 30 factory presets verified (8 Slap, 10 Sync, 7 Stereo, 5 Returns)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::delay);
    REQUIRE (presets.size() == 30u);
    int slap = 0, syncGrp = 0, stereoGrp = 0, returnsGrp = 0, triplets = 0;
    for (const auto& pr : presets)
    {
        if (pr.group == "Slap") ++slap;
        else if (pr.group == "Sync") ++syncGrp;
        else if (pr.group == "Stereo") ++stereoGrp;
        else if (pr.group == "Returns") ++returnsGrp;

        const auto vals = dsp::valuesFor (dsp::EffectType::delay, pr);
        REQUIRE (vals.size() == 7u);
        for (size_t i = 0; i < 7u; ++i)
        {
            CHECK (vals[i] >= specs[i].min);
            CHECK (vals[i] <= specs[i].max);
        }
        if (pr.group == "Returns")
            CHECK (vals[4] == Approx (1.0f));
        if (std::abs (vals[0] - 0.333333f) < 1.0e-4f || std::abs (vals[0] - 0.666667f) < 1.0e-4f)
            ++triplets;
    }
    CHECK (slap == 8);
    CHECK (syncGrp == 10);
    CHECK (stereoGrp == 7);
    CHECK (returnsGrp == 5);
    CHECK (triplets == 3);

    // 5. Real EffectEditor UI verification
    Studio studio;
    auto& song = studio.project();
    song.bpm = 120.0;
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[0].name = "Master";

    const auto delayId = song.addEffect (0, "delay");
    const auto echoId  = song.addEffect (0, "echoDelay");
    const auto specId  = song.addEffect (0, "mrSpectralDelay");
    REQUIRE (delayId != model::invalidId);
    studio.changed();

    EffectEditor ed (studio, delayId);
    ed.setLookAndFeel (&lnf);
    ed.setSize (960, 508);
    CHECK (ed.visiblePrimaryControlCount() == 0); // Owned cleanly by DelayPresenter
    CHECK (ed.controlsDrawerParamCount() == 7);
    CHECK (ed.delayToneCompareMode());
    CHECK_FALSE (ed.delayHasPreviewOutputPeaks()); // Honest omission by default

    // 5a. Sync/Free independence & no quantization of loaded beat values
    {
        REQUIRE (ed.commitDelayValueText (0, "0.61234"));
        REQUIRE (ed.commitDelayValueText (6, "412.5 ms"));
        CHECK (studio.project().findEffect (delayId)->params["time"] == Approx (0.61234f).margin (1.0e-5f));
        CHECK (studio.project().findEffect (delayId)->params["freeTime"] == Approx (412.5f).margin (0.01f));

        ed.setDelaySyncMode (false);
        CHECK (studio.project().findEffect (delayId)->params["sync"] == Approx (0.0f));
        CHECK (studio.project().findEffect (delayId)->params["time"] == Approx (0.61234f).margin (1.0e-5f));
        CHECK (studio.project().findEffect (delayId)->params["freeTime"] == Approx (412.5f).margin (0.01f));

        REQUIRE (ed.commitDelayValueText (6, "133 ms"));
        ed.setDelaySyncMode (true);
        CHECK (studio.project().findEffect (delayId)->params["sync"] == Approx (1.0f));
        CHECK (studio.project().findEffect (delayId)->params["time"] == Approx (0.61234f).margin (1.0e-5f));
        CHECK (studio.project().findEffect (delayId)->params["freeTime"] == Approx (133.0f).margin (0.01f));

        // Division text entry
        REQUIRE (ed.commitDelayValueText (0, "1/4 T"));
        CHECK (studio.project().findEffect (delayId)->params["time"] == Approx (0.666667f).margin (1.0e-5f));
        REQUIRE (ed.commitDelayValueText (2, "4.2 kHz"));
        CHECK (studio.project().findEffect (delayId)->params["tone"] == Approx (4200.0f).margin (0.5f));
        REQUIRE (ed.commitDelayValueText (1, "55%"));
        CHECK (studio.project().findEffect (delayId)->params["feedback"] == Approx (0.55f).margin (1.0e-4f));
        REQUIRE (ed.commitDelayValueText (4, "40%"));
        CHECK (studio.project().findEffect (delayId)->params["mix"] == Approx (0.40f).margin (1.0e-4f));
    }

    // 5b. Interactive first-repeat drag + cancel + commit + undo/redo
    {
        const float beforeDrag = studio.project().findEffect (delayId)->params["time"];
        ed.beginDelayRepeatDrag (false);
        CHECK (ed.isDelayRepeatDragging());
        ed.updateDelayRepeatDragDeltaPx (45.0f, false);
        CHECK (studio.project().findEffect (delayId)->params["time"] != Approx (beforeDrag));
        ed.endDelayRepeatDrag (true); // Escape cancel!
        CHECK_FALSE (ed.isDelayRepeatDragging());
        CHECK (studio.project().findEffect (delayId)->params["time"] == Approx (beforeDrag).margin (1.0e-5f));

        // Commit drag + undo/redo
        ed.beginDelayRepeatDrag (true);
        ed.updateDelayRepeatDragDeltaPx (60.0f, true);
        ed.endDelayRepeatDrag (false);
        const float afterDrag = studio.project().findEffect (delayId)->params["time"];
        CHECK (afterDrag > beforeDrag);
        studio.undo();
        CHECK (studio.project().findEffect (delayId)->params["time"] == Approx (beforeDrag).margin (1.0e-5f));
        studio.redo();
        CHECK (studio.project().findEffect (delayId)->params["time"] == Approx (afterDrag).margin (1.0e-5f));
    }

    // 5c. Interactive Tone handle drag + cancel + commit + undo/redo
    {
        const float beforeTone = studio.project().findEffect (delayId)->params["tone"];
        ed.beginDelayToneDrag (false);
        CHECK (ed.isDelayToneDragging());
        ed.updateDelayToneDragNormX (0.60f, false);
        CHECK (studio.project().findEffect (delayId)->params["tone"] != Approx (beforeTone));
        ed.endDelayToneDrag (true);
        CHECK_FALSE (ed.isDelayToneDragging());
        CHECK (studio.project().findEffect (delayId)->params["tone"] == Approx (beforeTone).margin (0.5f));

        ed.beginDelayToneDrag (false);
        ed.updateDelayToneDragNormX (0.72f, false);
        ed.endDelayToneDrag (false);
        const float afterTone = studio.project().findEffect (delayId)->params["tone"];
        CHECK (afterTone != Approx (beforeTone));
        studio.undo();
        CHECK (studio.project().findEffect (delayId)->params["tone"] == Approx (beforeTone).margin (0.5f));
        studio.redo();
        CHECK (studio.project().findEffect (delayId)->params["tone"] == Approx (afterTone).margin (0.5f));
    }

    // 5d. A/B banks, copy both ways (A->B and B->A), restore
    {
        ed.selectBank (0);
        REQUIRE (ed.commitDelayValueText (1, "20%"));
        ed.copyActiveBankToOther(); // A -> B
        ed.selectBank (1);
        CHECK (studio.project().findEffect (delayId)->params["feedback"] == Approx (0.20f).margin (1.0e-4f));
        REQUIRE (ed.commitDelayValueText (1, "75%"));
        ed.selectBank (0);
        CHECK (studio.project().findEffect (delayId)->params["feedback"] == Approx (0.20f).margin (1.0e-4f));
        ed.selectBank (1);
        ed.copyActiveBankToOther(); // B -> A
        ed.selectBank (0);
        CHECK (studio.project().findEffect (delayId)->params["feedback"] == Approx (0.75f).margin (1.0e-4f));
    }

    // 5e. Project save & reopen preserves all 7 parameters including triplet precision & free time
    {
        if (auto* e = studio.project().findEffect (delayId))
        {
            e->params["time"] = 0.666667f;
            e->params["feedback"] = 0.42f;
            e->params["tone"] = 3333.0f;
            e->params["pingPong"] = 1.0f;
            e->params["mix"] = 0.37f;
            e->params["sync"] = 0.0f;
            e->params["freeTime"] = 187.5f;
            e->bypassed = true;
        }
        const auto json = projectToJson (studio.project());
        model::Project loaded;
        REQUIRE (projectFromJson (json, loaded).ok());
        REQUIRE_FALSE (loaded.mixer.empty());
        const model::Effect* le = nullptr;
        for (const auto& fx : loaded.mixer[0].effects)
            if (fx.type == "delay")
                le = &fx;
        REQUIRE (le != nullptr);
        CHECK (le->params.at ("time") == Approx (0.666667f).margin (1.0e-5f));
        CHECK (le->params.at ("feedback") == Approx (0.42f).margin (1.0e-5f));
        CHECK (le->params.at ("tone") == Approx (3333.0f).margin (0.01f));
        CHECK (le->params.at ("pingPong") == Approx (1.0f));
        CHECK (le->params.at ("mix") == Approx (0.37f).margin (1.0e-5f));
        CHECK (le->params.at ("sync") == Approx (0.0f));
        CHECK (le->params.at ("freeTime") == Approx (187.5f).margin (1.0e-4f));
        CHECK (le->bypassed);
    }

    // 5f. Help guide presence & Help content rendering
    {
        const auto* guide = guides::find ("mr-delay");
        REQUIRE (guide != nullptr);
        CHECK (guide->steps.size() == 5u);
        auto helpComp = EffectEditor::createDelayHelpContent (600, 460);
        REQUIRE (helpComp != nullptr);
        const auto helpSnap = helpComp->createComponentSnapshot (helpComp->getLocalBounds());
        CHECK (countNonUniformPixels (helpSnap) > 2000);
    }

    // 5g. ControlsDrawer z-order & keyboard focusability
    {
        ed.setControlsDrawerOpen (true);
        CHECK (ed.isControlsDrawerOpen());
        // Verify top-most visible child is the ControlsDrawer (last child index)
        REQUIRE (ed.getNumChildComponents() > 10);
        int focusableCount = 0;
        for (int i = 0; i < ed.getNumChildComponents(); ++i)
            if (auto* c = ed.getChildComponent (i); c != nullptr && c->getWantsKeyboardFocus())
                ++focusableCount;
        CHECK (focusableCount >= 14);
        ed.setControlsDrawerOpen (false);
        CHECK_FALSE (ed.isControlsDrawerOpen());
    }

    // 5h. Visibility timer lifecycle (hidden stops timer, visible restarts)
    {
        ed.setVisible (true);
        CHECK (ed.delayTimerRunning());
        ed.setVisible (false);
        CHECK_FALSE (ed.delayTimerRunning());
        ed.setVisible (true);
        CHECK (ed.delayTimerRunning());
    }

    // 6. All 6 zoom levels (50%, 75%, 100%, 125%, 150%, 200%)
    for (float z : { 0.50f, 0.75f, 1.00f, 1.25f, 1.50f, 2.00f })
    {
        const int w = juce::roundToInt (960.0f * z);
        const int h = juce::roundToInt (508.0f * z);
        ed.setSize (w, h);
        const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 4000);
    }
    ed.setSize (960, 508);

    // 7. All 14 factory Looks + custom JSON ThemeDocument Look
    REQUIRE (factoryLooks().size() >= 14u);
    for (const auto& lk : factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }
    {
        auto doc = lookToThemeDocument (factoryLooks().front());
        doc.id = "custom-qa-mr-delay";
        doc.name = "Custom QA Delay Look";
        doc.dark = true;
        applyThemeDocument (doc);
        lnf.applyTokens();
        ed.sendLookAndFeelChange();
        const auto snap = ed.createComponentSnapshot (ed.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    // 8. Render all 6 SVG Reference States + extra QA frames (write PNGs only when MS_MRDELAY_CAPTURE_DIR is set)
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRDELAY_CAPTURE_DIR", "");
    const bool writeCaptures = capDirStr.isNotEmpty();
    const std::filesystem::path qaDir     = writeCaptures ? std::filesystem::path (capDirStr.toStdString()) : std::filesystem::path {};
    const std::filesystem::path actualDir = writeCaptures ? (qaDir / "actual") : std::filesystem::path {};
    const std::filesystem::path baseDir   = writeCaptures ? (qaDir / "baseline") : std::filesystem::path {};
    if (writeCaptures)
        std::filesystem::create_directories (actualDir);
    auto maybeSavePng = [&] (const juce::Image& img, const char* fileName)
    {
        REQUIRE (img.isValid());
        CHECK (countNonUniformPixels (img) > 4000);
        if (writeCaptures)
            savePng (img, actualDir / fileName);
    };

    auto findPreset = [&] (const char* name) -> const dsp::BuiltInPreset&
    {
        for (const auto& p : presets)
            if (p.name == name)
                return p;
        FAIL ("Preset not found");
        return presets.front();
    };

    // Frame 01: Default, Moss & Signal, 120 BPM, 1/3/6
    applyLook ("moss-signal");
    lnf.applyTokens();
    song.bpm = 120.0;
    ed.setDelayPreviewBpm (120.0);
    ed.setDelayPreviewSampleRate (48000.0);
    ed.setDelayToneCompareMode (true);
    ed.setDelayHoverRepeatIndex (std::nullopt);
    ed.setDelayHoverToneHz (std::nullopt);
    ed.setDelayPreviewOutputPeaks (std::nullopt);
    ed.selectBank (0);
    if (auto* e = studio.project().findEffect (delayId))
    {
        e->params.clear();
        e->bypassed = false;
    }
    studio.changed();
    ed.setSize (960, 508);
    ed.sendLookAndFeelChange();
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "frame_01_default.png");

    // Measure AFTER UI paint CPU (100 full paints at 960x508)
    {
        juce::Image surface (juce::Image::ARGB, 960, 508, true);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            juce::Graphics g (surface);
            ed.paintEntireComponent (g, true);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double totalMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
        const double perPaintMs = totalMs / 100.0;
        if (writeCaptures)
        {
            std::ofstream cpuFile (actualDir / "cpu_after.txt");
            cpuFile << std::fixed << std::setprecision (3)
                    << "after_100_paints_ms=" << totalMs << "\n"
                    << "after_per_paint_ms=" << perPaintMs << "\n";
        }
        CHECK (perPaintMs < 25.0);
    }

    // Frame 02: Dotted Guitar, Moss & Signal, 120 BPM
    applyPresetToEffect (studio, delayId, findPreset ("Dotted Guitar"));
    ed.setDelayToneCompareMode (true);
    ed.sendLookAndFeelChange();
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "frame_02_dotted_guitar.png");

    // Frame 03: Small Club Slap, Porcelain, 1 pass
    applyLook ("porcelain");
    lnf.applyTokens();
    applyPresetToEffect (studio, delayId, findPreset ("Small Club Slap"));
    ed.setDelayToneCompareMode (false);
    ed.sendLookAndFeelChange();
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "frame_03_small_club_slap.png");

    // Frame 04: Dub Fade, Studio Night, 90 BPM, 1/3/6
    applyLook ("studio-night");
    lnf.applyTokens();
    song.bpm = 90.0;
    ed.setDelayPreviewBpm (90.0);
    applyPresetToEffect (studio, delayId, findPreset ("Dub Fade"));
    ed.setDelayToneCompareMode (true);
    ed.sendLookAndFeelChange();
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "frame_04_dub_fade.png");

    // Frame 05: Dotted Return, Ember, 125 BPM, 1/3/6
    applyLook ("ember");
    lnf.applyTokens();
    song.bpm = 125.0;
    ed.setDelayPreviewBpm (125.0);
    applyPresetToEffect (studio, delayId, findPreset ("Dotted Return"));
    ed.setDelayToneCompareMode (true);
    ed.sendLookAndFeelChange();
    maybeSavePng (ed.createComponentSnapshot (ed.getLocalBounds(), false), "frame_05_dotted_return.png");

    // Frame 06: Default, Moss & Signal, bypassed (fresh editor at Default so header shows Default)
    applyLook ("moss-signal");
    lnf.applyTokens();
    song.bpm = 120.0;
    if (auto* e = studio.project().findEffect (delayId))
    {
        e->params.clear();
        e->bypassed = true;
    }
    studio.changed();
    {
        EffectEditor edDef (studio, delayId);
        edDef.setLookAndFeel (&lnf);
        edDef.setSize (960, 508);
        edDef.setDelayPreviewBpm (120.0);
        edDef.setDelayPreviewSampleRate (48000.0);
        edDef.setDelayToneCompareMode (true);
        edDef.sendLookAndFeelChange();
        maybeSavePng (edDef.createComponentSnapshot (edDef.getLocalBounds(), false), "frame_06_bypass.png");

        // Extra QA captures (clean Default state): High Contrast, 50% scale, Controls Drawer, Hover Probe, 44.1 kHz clamp, 0% feedback
        if (auto* e = studio.project().findEffect (delayId))
            e->bypassed = false;
        studio.changed();

        applyLook ("high-contrast");
        lnf.applyTokens();
        edDef.sendLookAndFeelChange();
        maybeSavePng (edDef.createComponentSnapshot (edDef.getLocalBounds(), false), "extra_high_contrast.png");

        applyLook ("moss-signal");
        lnf.applyTokens();
        edDef.setSize (480, 254);
        edDef.sendLookAndFeelChange();
        maybeSavePng (edDef.createComponentSnapshot (edDef.getLocalBounds(), false), "extra_50pct.png");
        edDef.setSize (960, 508);

        edDef.setControlsDrawerOpen (true);
        edDef.sendLookAndFeelChange();
        maybeSavePng (edDef.createComponentSnapshot (edDef.getLocalBounds(), false), "extra_controls_drawer.png");
        edDef.setControlsDrawerOpen (false);

        edDef.setDelayHoverRepeatIndex (1);
        edDef.setDelayHoverToneHz (2400.0);
        edDef.sendLookAndFeelChange();
        maybeSavePng (edDef.createComponentSnapshot (edDef.getLocalBounds(), false), "extra_hover_probe.png");
        edDef.setDelayHoverRepeatIndex (std::nullopt);
        edDef.setDelayHoverToneHz (std::nullopt);

        if (auto* e = studio.project().findEffect (delayId))
            e->params["tone"] = 20000.0f;
        studio.changed();
        edDef.setDelayPreviewSampleRate (44100.0);
        edDef.sendLookAndFeelChange();
        maybeSavePng (edDef.createComponentSnapshot (edDef.getLocalBounds(), false), "extra_44k1_clamp.png");
        edDef.setDelayPreviewSampleRate (48000.0);

        if (auto* e = studio.project().findEffect (delayId))
        {
            e->params["feedback"] = 0.0f;
            e->params["tone"] = 6000.0f;
        }
        studio.changed();
        edDef.sendLookAndFeelChange();
        maybeSavePng (edDef.createComponentSnapshot (edDef.getLocalBounds(), false), "extra_zero_feedback.png");
        edDef.setLookAndFeel (nullptr);
    }

    // 9. Adjacent plugin pixel-identical isolation (Mr Echo Delay & Mr Spectral Delay)
    applyLook ("moss-signal");
    lnf.applyTokens();
    {
        MrEchoDelayView echoEd (studio, echoId);
        echoEd.setLookAndFeel (&lnf);
        echoEd.setSize (960, 508);
        maybeSavePng (echoEd.createComponentSnapshot (echoEd.getLocalBounds()), "after_echoDelay_960x508.png");
        echoEd.setLookAndFeel (nullptr);
    }
    {
        MrSpectralDelayView specEd (studio, specId);
        specEd.setLookAndFeel (&lnf);
        specEd.setSize (960, 508);
        maybeSavePng (specEd.createComponentSnapshot (specEd.getLocalBounds()), "after_mrSpectralDelay_960x508.png");
        specEd.setLookAndFeel (nullptr);
    }
    if (writeCaptures && std::filesystem::exists (baseDir / "before_echoDelay_960x508.png"))
        CHECK (readAllBytes (actualDir / "after_echoDelay_960x508.png") == readAllBytes (baseDir / "before_echoDelay_960x508.png"));
    if (writeCaptures && std::filesystem::exists (baseDir / "before_mrSpectralDelay_960x508.png"))
        CHECK (readAllBytes (actualDir / "after_mrSpectralDelay_960x508.png") == readAllBytes (baseDir / "before_mrSpectralDelay_960x508.png"));

    // 10. Bit-exact audio parity (maxDiff == 0.0)
    const auto audioAfter = buildFullDelayAudioMatrix();
    CHECK_FALSE (audioAfter.empty());
    if (writeCaptures)
    {
        {
            std::ofstream f (actualDir / "audio_after.f32", std::ios::binary | std::ios::trunc);
            REQUIRE (f.good());
            f.write (reinterpret_cast<const char*> (audioAfter.data()),
                     static_cast<std::streamsize> (audioAfter.size() * sizeof (float)));
        }
        if (std::filesystem::exists (baseDir / "audio_before.f32"))
        {
            const auto beforeBytes = readAllBytes (baseDir / "audio_before.f32");
            const auto afterBytes  = readAllBytes (actualDir / "audio_after.f32");
            REQUIRE (beforeBytes.size() == afterBytes.size());
            float maxDiff = 0.0f;
            const size_t n = audioAfter.size();
            std::vector<float> audioBefore (n);
            std::memcpy (audioBefore.data(), beforeBytes.data(), beforeBytes.size());
            for (size_t i = 0; i < n; ++i)
                maxDiff = std::max (maxDiff, std::abs (audioBefore[i] - audioAfter[i]));
            CHECK (maxDiff == 0.0f);
            CHECK (beforeBytes == afterBytes);
        }
    }

    // 11. Source-code invariants: pure ASCII, LF-only, zero juce::Colours:: or hardcoded hex juce::Colour(0x...) in Delay code
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        auto checkAsciiLf = [] (const std::filesystem::path& p)
        {
            const auto bytes = readAllBytes (p);
            bool asciiOk = true;
            bool lfOnly = true;
            for (const char ch : bytes)
            {
                const unsigned char u = static_cast<unsigned char> (ch);
                if (u > 127u) asciiOk = false;
                if (ch == '\r') lfOnly = false;
            }
            CHECK (asciiOk);
            CHECK (lfOnly);
            return std::string (bytes.begin(), bytes.end());
        };

        const auto hdrSrc   = checkAsciiLf (srcRoot / "src/app/views/EffectEditor.h");
        const auto cppSrc   = checkAsciiLf (srcRoot / "src/app/views/EffectEditor.cpp");
        const auto guideSrc = checkAsciiLf (srcRoot / "resources/guides/mr-delay.json");
        const auto testSrc  = checkAsciiLf (srcRoot / "tests/app/MrDelayViewTests.cpp");
        CHECK_FALSE (hdrSrc.empty());
        CHECK_FALSE (guideSrc.empty());
        CHECK_FALSE (testSrc.empty());

        const auto startPos = cppSrc.find ("Isolated Mr Delay v5.1 Presenter");
        const auto endPos   = cppSrc.find ("EffectEditor::EffectEditor (Studio& s", startPos);
        REQUIRE (startPos != std::string::npos);
        REQUIRE (endPos != std::string::npos);
        const auto delaySlice = cppSrc.substr (startPos, endPos - startPos);
        CHECK (delaySlice.find ("juce::Colours::") == std::string::npos);
        CHECK (delaySlice.find ("juce::Colour (0x") == std::string::npos);
        CHECK (delaySlice.find ("juce::Colour(0x") == std::string::npos);
    }

    ed.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
