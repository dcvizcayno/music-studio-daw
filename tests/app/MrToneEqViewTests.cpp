#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrToneEqView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrToneEq.h>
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

    std::vector<float> defaultToneEqParams()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        std::vector<float> v;
        v.reserve (specs.size());
        for (const auto& sp : specs)
            v.push_back (sp.defaultValue);
        return v;
    }

    std::vector<float> renderToneEqCase (const std::vector<float>& params, bool bypassed,
                                         double sr, int frames, bool stereoIndependent = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrToneEq);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (frames)), r (static_cast<size_t> (frames));
        constexpr double tau = 2.0 * std::numbers::pi;
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float env = (i % 1600 < 800) ? 0.72f : 0.22f;
            const float s1 = 0.34f * static_cast<float> (std::sin (tau * 55.0 * t));
            const float s2 = 0.28f * static_cast<float> (std::sin (tau * 180.0 * t));
            const float s3 = 0.22f * static_cast<float> (std::sin (tau * 1400.0 * t));
            const float s4 = 0.18f * static_cast<float> (std::sin (tau * 7800.0 * t));
            l[static_cast<size_t> (i)] = env * (s1 + s2 + s3 + s4);
            r[static_cast<size_t> (i)] = stereoIndependent
                ? env * (0.60f * s2 - 0.95f * s4)
                : env * (0.92f * s1 - 0.85f * s2 + 1.05f * s3 - 0.80f * s4);
        }

        if (! bypassed)
        {
            for (int pos = 0; pos < frames; pos += 256)
            {
                const int chunk = std::min (256, frames - pos);
                fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
            }
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames * 2 + 1));
        for (int i = 0; i < frames; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (static_cast<float> (fx->latencySamples()));
        return out;
    }

    std::vector<float> renderToneEqParitySuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderToneEqCase (defaultToneEqParams(), false, 48000.0, 4800));
        append (renderToneEqCase (defaultToneEqParams(), true,  48000.0, 4800));
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrToneEq))
            append (renderToneEqCase (dsp::valuesFor (dsp::EffectType::mrToneEq, p), false, 48000.0, 4800));
        append (renderToneEqCase ({ 16.0f, 400.0f, 3000.0f, 16.0f, 18.0f, 0.0f }, false, 48000.0, 4800));
        append (renderToneEqCase ({ -16.0f, 50.0f, 10000.0f, -16.0f, -12.0f, 6.0f }, false, 48000.0, 4800));
        append (renderToneEqCase ({ 6.0f, 110.0f, 6500.0f, 5.0f, 4.0f, -2.0f }, false, 44100.0, 4410, true));
        append (renderToneEqCase ({ 6.0f, 110.0f, 6500.0f, 5.0f, 4.0f, -2.0f }, false, 96000.0, 4800));
        return all;
    }

    void generateGrooveBuffers (std::vector<float>& preL, std::vector<float>& preR,
                                std::vector<float>& postL, std::vector<float>& postR,
                                const std::array<float, 6>& params, double sr = 48000.0, int sourceMode = 0)
    {
        constexpr int n = dsp::mrToneEq::analysisFftSize;
        constexpr int settle = 2048;
        const int total = n + settle + dsp::mrToneEq::analysisLatencySamples;
        std::vector<float> srcL (static_cast<size_t> (total), 0.0f);
        std::vector<float> srcR (static_cast<size_t> (total), 0.0f);

        constexpr double tau = 2.0 * std::numbers::pi;
        std::uint32_t seed = 93u;
        auto nextRand = [&seed]() -> float
        {
            seed = static_cast<std::uint32_t> ((static_cast<std::uint64_t> (seed) * 16807u) % 2147483647u);
            return 2.0f * static_cast<float> (seed) / 2147483647.0f - 1.0f;
        };

        float pinkL = 0.0f, pinkR = 0.0f, redL = 0.0f, redR = 0.0f, prevL = 0.0f, prevR = 0.0f;
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double u = std::fmod (t, 0.5);
            const double m = std::fmod (t, 0.25);
            const float nL = nextRand();
            const float nR = nextRand();
            pinkL = 0.97f * pinkL + 0.15f * nL;
            pinkR = 0.97f * pinkR + 0.15f * nR;
            redL = 0.997f * redL + 0.032f * nL;
            redR = 0.997f * redR + 0.032f * nR;

            if (sourceMode == 1)
            {
                // Plucked harmonic strings (used for Vocal silk & Velvet top preview frames)
                double pL = 0.0, pR = 0.0;
                for (int h = 1; h <= 8; ++h)
                {
                    pL += std::sin (tau * 220.0 * 0.9988 * h * m + 0.15 * h) * std::exp (-(6.0 + 1.5 * h) * m) / h;
                    pR += std::sin (tau * 220.0 * 1.0012 * h * m + 0.15 * h) * std::exp (-(6.0 + 1.5 * h) * m) / h;
                }
                srcL[static_cast<size_t> (i)] = static_cast<float> (0.34 * pL + 0.04 * (pinkL + 0.2f * nL));
                srcR[static_cast<size_t> (i)] = static_cast<float> (0.32 * pR + 0.04 * (pinkR + 0.2f * nR));
            }
            else if (sourceMode == 2)
            {
                // Broadband pink/white mix
                srcL[static_cast<size_t> (i)] = 0.24f * (0.36f * nL + pinkL + redL);
                srcR[static_cast<size_t> (i)] = 0.24f * (0.36f * nR + pinkR + redR);
            }
            else
            {
                // Full-range studio groove
                const double kick = 0.34 * std::sin (tau * (52.0 * u + 2.3 * (1.0 - std::exp (-u * 47.0)))) * std::exp (-u * 14.0);
                const double bass = 0.16 * (std::sin (tau * 55.0 * u) + 0.32 * std::sin (tau * 110.0 * u) + 0.17 * std::sin (tau * 165.0 * u));
                double pluck = 0.0;
                for (int h = 1; h <= 8; ++h)
                    pluck += std::sin (tau * 220.0 * h * m + 0.15 * h) * std::exp (-(7.0 + 1.6 * h) * m) / h;
                const double hatL = 0.046 * (nL - prevL) * std::exp (-m * 36.0);
                const double hatR = 0.046 * (nR - prevR) * std::exp (-m * 36.0);
                prevL = nL;
                prevR = nR;
                srcL[static_cast<size_t> (i)] = static_cast<float> (kick + bass + 0.16 * pluck + hatL + 0.04 * (pinkL + redL));
                srcR[static_cast<size_t> (i)] = static_cast<float> (kick + bass + 0.15 * pluck + hatR + 0.04 * (pinkR + redR));
            }
        }

        auto fx = dsp::createEffect (dsp::EffectType::mrToneEq);
        fx->prepare (sr, 256);
        for (int i = 0; i < 6; ++i)
            fx->setParam (i, params[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> procL = srcL;
        std::vector<float> procR = srcR;
        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (procL.data() + pos, procR.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        // Latency-aligned slice
        preL.assign (srcL.begin() + settle, srcL.begin() + settle + n);
        preR.assign (srcR.begin() + settle, srcR.begin() + settle + n);
        const int lat = fx->latencySamples();
        postL.assign (procL.begin() + settle + lat, procL.begin() + settle + lat + n);
        postR.assign (procR.begin() + settle + lat, procR.begin() + settle + lat + n);
    }

    void setParams (Studio& studio, model::Id fxId, const std::array<float, 6>& vals)
    {
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        REQUIRE (specs.size() == 6u);
        for (size_t i = 0; i < 6u; ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();
    }
}

TEST_CASE ("Mr Tone EQ v5.1 parameter contract, factory presets, response math, and bit-exact DSP parity", "[uiV51][mrToneEq][parity]")
{
    // 1. Parameter contract (exact 6 IDs in serialized order)
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
    REQUIRE (specs.size() == 6u);
    CHECK (std::string (specs[0].id) == "lowGain");
    CHECK (std::string (specs[1].id) == "lowFreq");
    CHECK (std::string (specs[2].id) == "highFreq");
    CHECK (std::string (specs[3].id) == "highGain");
    CHECK (std::string (specs[4].id) == "input");
    CHECK (std::string (specs[5].id) == "output");

    CHECK (specs[0].min == -16.0f); CHECK (specs[0].max == 16.0f); CHECK (specs[0].defaultValue == 0.0f);
    CHECK (specs[1].min == 50.0f);  CHECK (specs[1].max == 400.0f); CHECK (specs[1].defaultValue == 100.0f); CHECK (specs[1].logarithmic);
    CHECK (specs[2].min == 3000.0f); CHECK (specs[2].max == 10000.0f); CHECK (specs[2].defaultValue == 6000.0f); CHECK (specs[2].logarithmic);
    CHECK (specs[3].min == -16.0f); CHECK (specs[3].max == 16.0f); CHECK (specs[3].defaultValue == 0.0f);
    CHECK (specs[4].min == -18.0f); CHECK (specs[4].max == 18.0f); CHECK (specs[4].defaultValue == 0.0f);
    CHECK (specs[5].min == -18.0f); CHECK (specs[5].max == 18.0f); CHECK (specs[5].defaultValue == 0.0f);

    // 2. Exact 6 factory presets (Studio contour & Velvet top remain preview examples only!)
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrToneEq);
    REQUIRE (presets.size() == 6u);
    CHECK (presets[0].id == "mrToneMasterPolish");
    CHECK (presets[1].id == "mrToneWarmMixBus");
    CHECK (presets[2].id == "mrToneVocalSilk");
    CHECK (presets[3].id == "mrToneBassWeight");
    CHECK (presets[4].id == "mrToneDrumBusMojo");
    CHECK (presets[5].id == "mrToneTransformerOnly");

    // 3. Analytic response math: flat default, half-gain turnover at 100 Hz and 6 kHz, boost/cut symmetry, coordinate invertibility
    for (double f : { 20.0, 50.0, 100.0, 500.0, 1000.0, 6000.0, 20000.0 })
    {
        CHECK (dsp::mrToneEq::shelfMagnitudeDb (f, 100.0, 0.0, 6000.0, 0.0) == Approx (0.0).margin (1.0e-9));
        CHECK (dsp::mrToneEq::shelfMagnitudeDb (f, 250.0, 0.0, 4000.0, 0.0) == Approx (0.0).margin (1.0e-9));
    }
    CHECK (dsp::mrToneEq::shelfMagnitudeDb (100.0, 100.0,  8.0, 6000.0,  0.0) == Approx ( 4.0).margin (1.0e-3));
    CHECK (dsp::mrToneEq::shelfMagnitudeDb (100.0, 100.0, -8.0, 6000.0,  0.0) == Approx (-4.0).margin (1.0e-3));
    CHECK (dsp::mrToneEq::shelfMagnitudeDb (6000.0, 100.0, 0.0, 6000.0,  8.0) == Approx ( 4.0).margin (1.0e-3));
    CHECK (dsp::mrToneEq::shelfMagnitudeDb (6000.0, 100.0, 0.0, 6000.0, -8.0) == Approx (-4.0).margin (1.0e-3));
    CHECK (dsp::mrToneEq::shelfMagnitudeDb (120.0, 110.0, 6.0, 6500.0, 5.0)
           + dsp::mrToneEq::shelfMagnitudeDb (120.0, 110.0, -6.0, 6500.0, -5.0) == Approx (0.0).margin (1.0e-6));

    // Coordinate projection round-trip
    for (double f : { 20.0, 50.0, 100.0, 400.0, 1000.0, 6000.0, 10000.0, 20000.0 })
        CHECK (MrToneEqView::logicalXToFreq (MrToneEqView::freqToLogicalX (f)) == Approx (f).epsilon (1.0e-4));
    for (int rng : { 6, 12, 18, 24 })
        for (double db : { -12.0, -6.0, 0.0, 4.0, 6.0, 12.0 })
            CHECK (MrToneEqView::logicalYToGain (MrToneEqView::gainToLogicalY (db, rng), rng) == Approx (db).margin (1.0e-4));

    // Half-gain inverse solver: dragging low shelf at 100 Hz to +4.0 dB combined (with high shelf flat) yields +8.0 dB shelf gain
    const std::array<float, 6> flat {{ 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f }};
    CHECK (MrToneEqView::solveShelfGainForTargetCombined (0, 100.0, 4.0, flat) == Approx (8.0).margin (1.0e-3));
    CHECK (MrToneEqView::solveShelfGainForTargetCombined (1, 6000.0, -4.0, flat) == Approx (-8.0).margin (1.0e-3));

    // 4. Stereo-power FFT analyzer checks: mono, hard-panned, opposite-polarity stereo (must NOT cancel!)
    {
        constexpr int n = dsp::mrToneEq::analysisFftSize;
        const double binExactHz = 170.0 * 48000.0 / static_cast<double> (n);
        std::vector<float> l (static_cast<size_t> (n)), rMono (static_cast<size_t> (n)), rZero (static_cast<size_t> (n), 0.0f), rInv (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
        {
            const float s = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * binExactHz * i / 48000.0));
            l[static_cast<size_t> (i)] = s;
            rMono[static_cast<size_t> (i)] = s;
            rInv[static_cast<size_t> (i)] = -s;
        }
        const auto fMono = MrToneEqView::analyzeStereoBuffers (l.data(), rMono.data(), l.data(), rMono.data(), n, 48000.0);
        const auto fPan  = MrToneEqView::analyzeStereoBuffers (l.data(), rZero.data(), l.data(), rZero.data(), n, 48000.0);
        const auto fInv  = MrToneEqView::analyzeStereoBuffers (l.data(), rInv.data(),  l.data(), rInv.data(),  n, 48000.0);
        const float maxMono = *std::max_element (fMono.postDb.begin(), fMono.postDb.end());
        const float maxPan  = *std::max_element (fPan.postDb.begin(),  fPan.postDb.end());
        const float maxInv  = *std::max_element (fInv.postDb.begin(),  fInv.postDb.end());
        CHECK (maxMono == Approx (-6.02f).margin (0.20f));
        CHECK (maxInv  == Approx (maxMono).margin (0.05f));          // opposite-polarity stereo NEVER cancels!
        CHECK (maxPan  == Approx (maxMono - 3.01f).margin (0.25f));  // hard-panned is -3 dB power average
        CHECK (fPan.peakDbL == Approx (-6.02f).margin (0.1f));
        CHECK (fPan.peakDbR < -100.0f);
    }

    // 5. Bit-exact DSP parity check against baseline_audio.bin when MS_TONE_EQ_CAPTURE_DIR is set
    const auto postSuite = renderToneEqParitySuite();
    REQUIRE (postSuite.size() > 10000u);
    const auto deterministicAgain = renderToneEqParitySuite();
    REQUIRE (postSuite == deterministicAgain);

    const char* capEnv = std::getenv ("MS_TONE_EQ_CAPTURE_DIR");
    if (capEnv != nullptr && capEnv[0] != '\0')
    {
        const std::filesystem::path baseBin = std::filesystem::path (capEnv) / "baseline" / "baseline_audio.bin";
        if (std::filesystem::exists (baseBin))
        {
            std::ifstream in (baseBin, std::ios::binary);
            REQUIRE (in.good());
            std::uint64_t count = 0;
            in.read (reinterpret_cast<char*> (&count), sizeof (count));
            REQUIRE (count == postSuite.size());
            std::vector<float> baseline (static_cast<size_t> (count));
            in.read (reinterpret_cast<char*> (baseline.data()), static_cast<std::streamsize> (count * sizeof (float)));
            float maxDiff = 0.0f;
            for (size_t i = 0; i < baseline.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (baseline[i] - postSuite[i]));
            CHECK (maxDiff == 0.0f);
        }
    }
}

TEST_CASE ("Mr Tone EQ v5.1 native editor: interactions, undo, A/B, Compare, Hold, overlays, themes, scaling, and QA captures", "[uiV51][mrToneEq][ui]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedMotion = setup::reducedMotionEnabled();

    applyLook ("moss-signal");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    song.mixer[1].name = "Tone Bus";
    const auto fxId = song.addEffect (1, "mrToneEq");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrToneEqView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (MrToneEqView::baseWidth, MrToneEqView::baseHeight);
    view.resized();

    // 1. Exact 960 x 560 base dimensions, flat Default state
    CHECK (MrToneEqView::baseWidth == 960);
    CHECK (MrToneEqView::baseHeight == 560);
    CHECK (view.currentScale() == Approx (1.0f).margin (0.01f));
    CHECK (view.currentPresetLabel() == "Default");
    CHECK_FALSE (view.canDeleteCurrentPreset());
    CHECK (view.isActiveOn());
    CHECK (view.rangeDb() == 12);
    CHECK (view.controlsDrawerParamCount() == 6);

    // 2. Two-axis shelf handle drag updates BOTH freq & gain and undoes as ONE grouped step
    {
        setParams (studio, fxId, { 6.0f, 110.0f, 6500.0f, 5.0f, 4.0f, -2.0f });
        view.beginNodeDrag (0);
        const float targetX = MrToneEqView::freqToLogicalX (160.0);
        const float targetY = MrToneEqView::gainToLogicalY (-1.7, view.rangeDb());
        view.updateNodeDragLogical (0, targetX, targetY);
        view.endNodeDrag (false);

        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        CHECK (e->params.at ("lowFreq") == Approx (160.0f).margin (2.0f));
        CHECK (e->params.at ("lowGain") < 0.0f);

        // Single undo restores BOTH lowFreq and lowGain together!
        REQUIRE (studio.undo());
        CHECK (studio.project().findEffect (fxId)->params.at ("lowFreq") == Approx (110.0f).margin (0.1f));
        CHECK (studio.project().findEffect (fxId)->params.at ("lowGain") == Approx (6.0f).margin (0.1f));
    }

    // 3. Double-click / resetShelfPair & exact numeric entry (single and pair)
    {
        CHECK (view.commitValueText (dsp::mrToneEq::lowGainIndex, "+4.5 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("lowGain") == Approx (4.5f).margin (0.01f));
        CHECK (view.commitValueText (dsp::mrToneEq::highFreqIndex, "7.50 kHz"));
        CHECK (studio.project().findEffect (fxId)->params.at ("highFreq") == Approx (7500.0f).margin (1.0f));
        CHECK_FALSE (view.commitValueText (dsp::mrToneEq::lowGainIndex, "not-a-number"));

        CHECK (view.commitShelfPairText (0, "140 Hz", "-2.5 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("lowFreq") == Approx (140.0f).margin (0.1f));
        CHECK (studio.project().findEffect (fxId)->params.at ("lowGain") == Approx (-2.5f).margin (0.01f));

        view.resetShelfPair (0);
        CHECK (studio.project().findEffect (fxId)->params.at ("lowFreq") == Approx (100.0f).margin (0.1f));
        CHECK (studio.project().findEffect (fxId)->params.at ("lowGain") == Approx (0.0f).margin (0.01f));
    }

    // 4. Range +/-6 auto-expands when handles exceed +/-6 dB
    {
        setParams (studio, fxId, { 14.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f });
        view.setRangeDb (6);
        CHECK (view.rangeDb() == 12); // auto-expanded so handle stays reachable!
    }

    // 5. A/B banks, Compare B, Restore, Init, and factory preset protection
    {
        view.resetBankToInit();
        view.selectBank (1);
        CHECK (view.activeBankIndex() == 1);
        view.resetBankToInit();
        view.selectBank (0);
        REQUIRE (view.applyFactoryPresetById ("mrToneVocalSilk"));
        CHECK (view.currentPresetLabel() == "Vocal silk & body");
        CHECK_FALSE (view.canDeleteCurrentPreset());
        CHECK_FALSE (view.deleteCurrentUserPresetDirect());

        view.setCompare (true);
        CHECK (view.isCompare());
        const auto bankB = view.bankValues (1);
        CHECK (bankB[dsp::mrToneEq::lowGainIndex] == Approx (0.0f));
        CHECK (bankB[dsp::mrToneEq::highGainIndex] == Approx (0.0f));

        // Edit A and Restore reverts A only without disturbing B
        CHECK (view.commitValueText (dsp::mrToneEq::lowGainIndex, "+9.0"));
        CHECK (view.currentPresetLabel() == "Vocal silk & body *");
        view.restoreActiveBankToPreset();
        CHECK (studio.project().findEffect (fxId)->params.at ("lowGain") == Approx (-1.5f).margin (0.01f));
        CHECK (view.bankValues (1)[dsp::mrToneEq::lowGainIndex] == Approx (0.0f));

        // Copy A -> B
        view.copyActiveBankToOther();
        CHECK (view.bankValues (1)[dsp::mrToneEq::lowGainIndex] == Approx (-1.5f).margin (0.01f));
        view.setCompare (false);
    }

    // 6. Hover probe, Hold freeze, Pre/Post independent switches, and Bypass
    {
        setParams (studio, fxId, { 8.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f });
        view.setHoverLogicalPointForTest (juce::Point<float> (MrToneEqView::freqToLogicalX (100.0), 200.0f));
        CHECK (view.isHoverProbeVisible());
        CHECK (view.hoverProbeText().contains ("100 Hz"));
        CHECK (view.hoverProbeText().contains ("+4.0 dB"));
        view.setHoverLogicalPointForTest (std::nullopt);
        CHECK_FALSE (view.isHoverProbeVisible());

        std::vector<float> preL, preR, postL, postR;
        generateGrooveBuffers (preL, preR, postL, postR, { 8.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f });
        view.feedAnalysisBuffersForTest (preL.data(), preR.data(), postL.data(), postR.data(), static_cast<int> (preL.size()), 48000.0);
        REQUIRE (view.displayedSpectrum().valid);
        const float heldPeakL = view.displayedSpectrum().peakDbL;

        // Hold freezes analyzer frame even when silence arrives
        view.setHold (true);
        std::vector<float> zeros (static_cast<size_t> (dsp::mrToneEq::analysisFftSize), 0.0f);
        view.feedAnalysisBuffersForTest (zeros.data(), zeros.data(), zeros.data(), zeros.data(), static_cast<int> (zeros.size()), 48000.0);
        CHECK (view.displayedSpectrum().peakDbL == Approx (heldPeakL));
        view.setHold (false);
        view.clearAnalysisForTest();

        view.setShowPre (false);
        CHECK_FALSE (view.isShowPre());
        CHECK (view.isShowPost());
        view.setShowPre (true);
    }

    // 7. Owner-contained non-modal overlays stay strictly inside owner bounds at 100% and 50% scale
    for (auto kind : { MrToneEqView::OverlayKind::controlsDrawer,
                       MrToneEqView::OverlayKind::presetPicker,
                       MrToneEqView::OverlayKind::numericEntry,
                       MrToneEqView::OverlayKind::savePreset,
                       MrToneEqView::OverlayKind::rangePicker,
                       MrToneEqView::OverlayKind::lookPicker,
                       MrToneEqView::OverlayKind::helpGuide })
    {
        view.openOverlay (kind, dsp::mrToneEq::lowGainIndex);
        CHECK (view.currentOverlay() == kind);
        const auto ovBounds = view.activeOverlayBounds();
        CHECK_FALSE (ovBounds.isEmpty());
        CHECK (view.getLocalBounds().contains (ovBounds));
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
        view.closeOverlay();
        CHECK (view.currentOverlay() == MrToneEqView::OverlayKind::none);
    }

    // 8. Legacy session round-trip (JSON save/reload preserves mrToneEq and all 6 parameters)
    {
        setParams (studio, fxId, { 3.5f, 80.0f, 3500.0f, -1.5f, 9.0f, 0.0f });
        const auto json = projectToJson (studio.project());
        model::Project loaded;
        REQUIRE (projectFromJson (json, loaded).ok());
        REQUIRE (loaded.mixer.size() > 1u);
        REQUIRE_FALSE (loaded.mixer[1].effects.empty());
        const auto& reloadedFx = loaded.mixer[1].effects.front();
        CHECK (reloadedFx.type == "mrToneEq");
        CHECK (reloadedFx.params.at ("lowGain") == Approx (3.5f));
        CHECK (reloadedFx.params.at ("lowFreq") == Approx (80.0f));
        CHECK (reloadedFx.params.at ("highFreq") == Approx (3500.0f));
        CHECK (reloadedFx.params.at ("highGain") == Approx (-1.5f));
        CHECK (reloadedFx.params.at ("input") == Approx (9.0f));
        CHECK (reloadedFx.params.at ("output") == Approx (0.0f));
    }

    // 9. All 14 factory Looks + 1 custom JSON Look + 50%, 100%, 150%, 200% scaling
    for (const auto& lk : ui::factoryLooks())
    {
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
    }
    {
        auto customDoc = ui::lookToThemeDocument (ui::factoryLooks().front());
        customDoc.id = "user.custom-tone-eq-qa";
        customDoc.name = "Custom Tone QA";
        ui::applyThemeDocument (customDoc);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 10000);
    }

    for (float sc : { 0.5f, 1.0f, 1.5f, 2.0f })
    {
        const int w = juce::roundToInt (static_cast<float> (MrToneEqView::baseWidth) * sc);
        const int h = juce::roundToInt (static_cast<float> (MrToneEqView::baseHeight) * sc);
        view.setSize (w, h);
        view.resized();
        CHECK (view.currentScale() == Approx (sc).margin (0.02f));
        CHECK (view.getLocalBounds().contains (view.plotRectPixels()));
        auto snap = view.createComponentSnapshot (view.getLocalBounds());
        CHECK (countNonUniformPixels (snap) > 8000);
    }
    view.setSize (MrToneEqView::baseWidth, MrToneEqView::baseHeight);
    view.resized();

    // 10. Capture all 6 SVG reference visual states + Bypassed + Help overlay + CPU/paint metrics when MS_TONE_EQ_CAPTURE_DIR is set
    const char* capEnv = std::getenv ("MS_TONE_EQ_CAPTURE_DIR");
    if (capEnv != nullptr && capEnv[0] != '\0')
    {
        const std::filesystem::path capDir = std::filesystem::path (capEnv) / "actual";
        std::filesystem::create_directories (capDir);

        auto captureState = [&] (const std::string& filename,
                                 const char* lookId,
                                 const std::array<float, 6>& vals,
                                 const std::string& presetId,
                                 int rangeDbVal,
                                 bool preOn,
                                 bool postOn,
                                 bool holdOn,
                                 bool compareOn,
                                 bool bypassedOn,
                                 int sourceMode,
                                 int targetW = 960,
                                 int targetH = 560)
        {
            applyLook (lookId);
            lnf.applyTokens();
            view.lookAndFeelChanged();
            view.setSize (targetW, targetH);
            view.resized();

            view.selectBank (1);
            view.resetBankToInit();
            view.selectBank (0);
            if (! presetId.empty())
                REQUIRE (view.applyFactoryPresetById (presetId));
            else
                setParams (studio, fxId, vals);
            if (auto* e = studio.project().findEffect (fxId))
                e->bypassed = bypassedOn;
            studio.changed();

            view.setHold (false);
            view.setShowPre (preOn);
            view.setShowPost (postOn);
            view.setCompare (compareOn);
            view.setRangeDb (rangeDbVal);

            std::vector<float> preL, preR, postL, postR;
            generateGrooveBuffers (preL, preR, postL, postR, vals, 48000.0, sourceMode);
            view.feedAnalysisBuffersForTest (preL.data(), preR.data(), postL.data(), postR.data(),
                                             static_cast<int> (preL.size()), 48000.0);
            if (holdOn)
                view.setHold (true);

            auto snap = view.createComponentSnapshot (view.getLocalBounds());
            savePng (snap, capDir / filename);
        };

        // 01: Studio contour / Both shelves (Moss & Signal, +/-12 dB, Pre+Post, 1920x1120 2x + 960x560 1x)
        captureState ("01_studio_contour_2x.png", "moss-signal", { 6.0f, 110.0f, 6500.0f, 5.0f, 4.0f, -2.0f }, "", 12, true, true, false, false, false, 0, 1920, 1120);
        captureState ("01_studio_contour.png", "moss-signal", { 6.0f, 110.0f, 6500.0f, 5.0f, 4.0f, -2.0f }, "", 12, true, true, false, false, false, 0);
        // 02: Vocal silk & body / Compare B (Studio Night, +/-6 dB, Pre+Post, Compare B ON)
        captureState ("02_vocal_silk_compare.png", "studio-night", { -1.5f, 140.0f, 8000.0f, 2.5f, 4.0f, 0.0f }, "mrToneVocalSilk", 6, true, true, false, true, false, 1);
        // 03: Bass transformer weight / Held spectrum (Porcelain light Look, +/-6 dB, Pre+Post, Hold ON)
        captureState ("03_bass_weight_held_porcelain.png", "porcelain", { 3.5f, 80.0f, 3500.0f, -1.5f, 9.0f, 0.0f }, "mrToneBassWeight", 6, true, true, true, false, false, 0);
        // 04: Velvet top / Tone balance (Dusk Rose, +/-12 dB, Post only)
        captureState ("04_velvet_top_dusk_rose.png", "dusk-rose", { 4.5f, 160.0f, 4500.0f, -5.0f, 7.0f, -1.5f }, "", 12, false, true, false, false, false, 1);
        // 05: Transformer colour only / Pre and post (Sea Glass, +/-12 dB, Pre+Post)
        captureState ("05_transformer_colour_sea_glass.png", "sea-glass", { 0.0f, 100.0f, 6000.0f, 0.0f, 12.0f, 0.0f }, "mrToneTransformerOnly", 12, true, true, false, false, false, 0);
        // 06: Default / Flat response (High Contrast, +/-18 dB, Pre only)
        captureState ("06_default_flat_high_contrast.png", "high-contrast", { 0.0f, 100.0f, 6000.0f, 0.0f, 0.0f, 0.0f }, "default", 18, true, false, false, false, false, 2);
        // Bonus: Bypassed state & 50% scale & Help overlay
        captureState ("07_bypassed_moss_signal.png", "moss-signal", { 6.0f, 110.0f, 6500.0f, 5.0f, 4.0f, -2.0f }, "", 12, true, true, false, false, true, 0);
        captureState ("08_scale_50pct.png", "moss-signal", { 6.0f, 110.0f, 6500.0f, 5.0f, 4.0f, -2.0f }, "", 12, true, true, false, false, false, 0, 480, 280);

        view.setSize (960, 560);
        view.resized();
        view.openOverlay (MrToneEqView::OverlayKind::helpGuide);
        savePng (view.createComponentSnapshot (view.getLocalBounds()), capDir / "09_help_overlay.png");
        view.closeOverlay();

        // Post-redesign DSP CPU & UI paint benchmarks
        std::ofstream met (capDir / "after_metrics.txt", std::ios::binary);
        REQUIRE (met.good());
        for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrToneEq);
            fx->prepare (sr, 256);
            fx->setParam (dsp::mrToneEq::lowGainIndex, 6.0f);
            fx->setParam (dsp::mrToneEq::lowFreqIndex, 110.0f);
            fx->setParam (dsp::mrToneEq::highFreqIndex, 6500.0f);
            fx->setParam (dsp::mrToneEq::highGainIndex, 5.0f);
            fx->setParam (dsp::mrToneEq::inputIndex, 9.0f);
            fx->setParam (dsp::mrToneEq::outputIndex, -2.0f);
            std::vector<float> l (256, 0.1f), r (256, -0.1f);
            constexpr int blocks = 1000;
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; ++b)
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            const auto t1 = std::chrono::steady_clock::now();
            const double closedMs = std::chrono::duration<double, std::milli> (t1 - t0).count();
            met << "dsp_closed_" << static_cast<int> (sr) << "Hz_1000x256_ms=" << std::fixed << std::setprecision (3) << closedMs << "\n";

            dsp::mrToneEq::addAnalysisSubscriber (*fx);
            const auto t2 = std::chrono::steady_clock::now();
            for (int b = 0; b < blocks; ++b)
                fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
            const auto t3 = std::chrono::steady_clock::now();
            const double openMs = std::chrono::duration<double, std::milli> (t3 - t2).count();
            dsp::mrToneEq::removeAnalysisSubscriber (*fx);
            met << "dsp_tap_on_" << static_cast<int> (sr) << "Hz_1000x256_ms=" << std::fixed << std::setprecision (3) << openMs << "\n";
        }

        juce::Image buf (juce::Image::ARGB, 960, 560, true);
        const auto p0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            juce::Graphics g (buf);
            view.paintEntireComponent (g, false);
        }
        const auto p1 = std::chrono::steady_clock::now();
        const double paintTotal = std::chrono::duration<double, std::milli> (p1 - p0).count();
        met << "after_paint_100_ms=" << std::fixed << std::setprecision (3) << paintTotal << "\n";
        met << "after_paint_avg_ms=" << std::fixed << std::setprecision (3) << (paintTotal / 100.0) << "\n";
    }

    // 11. Multi-instance open/teardown safety
    {
        std::vector<std::unique_ptr<MrToneEqView>> multi;
        for (int i = 0; i < 4; ++i)
        {
            auto inst = std::make_unique<MrToneEqView> (studio, fxId);
            inst->setLookAndFeel (&lnf);
            inst->setSize (960, 560);
            inst->resized();
            multi.push_back (std::move (inst));
        }
        for (auto& inst : multi)
            inst->setLookAndFeel (nullptr);
        multi.clear();
    }

    // 12. Source hygiene invariants: pure ASCII (<= 127), LF-only, zero juce::Colours::, zero hardcoded hex juce::Colour(0x...)
    {
        const std::filesystem::path root (MS_SOURCE_DIR);
        for (const auto& rel : { "src/dsp/include/ms/dsp/MrToneEq.h",
                                 "src/dsp/src/MrToneEq.cpp",
                                 "src/app/views/MrToneEqView.h",
                                 "src/app/views/MrToneEqView.cpp",
                                 "resources/guides/mr-tone-eq.json",
                                 "tests/dsp/MrToneEqTests.cpp",
                                 "tests/app/MrToneEqViewTests.cpp" })
        {
            const std::string content = readWholeFile (root / rel);
            INFO (rel);
            bool allAscii = true;
            bool hasCr = false;
            for (const unsigned char c : content)
            {
                if (c > 127) allAscii = false;
                if (c == '\r') hasCr = true;
            }
            CHECK (allAscii);
            CHECK_FALSE (hasCr);
        }

        for (const auto& rel : { "src/app/views/MrToneEqView.h", "src/app/views/MrToneEqView.cpp" })
        {
            const std::string src = readWholeFile (root / rel);
            INFO (rel);
            CHECK (src.find ("juce::Colours::") == std::string::npos);
            CHECK (src.find ("juce::Colour (0x") == std::string::npos);
            CHECK (src.find ("juce::Colour(0x") == std::string::npos);
            CHECK (src.find ("DialogWindow") == std::string::npos);
        }
    }

    view.setLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (savedReducedMotion);
    applyLook (savedLookBefore);
    lnf.applyTokens();
}
