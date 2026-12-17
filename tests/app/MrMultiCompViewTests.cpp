#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/MrMultiCompView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrMultiComp.h>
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

    std::vector<float> defaultParamVector()
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMultiComp);
        std::vector<float> v;
        v.reserve (specs.size());
        for (const auto& sp : specs)
            v.push_back (sp.defaultValue);
        return v;
    }

    std::vector<float> renderCase (const std::vector<float>& params, double sr = 48000.0, int frames = 9600)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrMultiComp);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (frames)), r (static_cast<size_t> (frames));
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float env = (i % 2400 < 900) ? 0.85f : 0.14f;
            const float sLow  = 0.45f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 75.0 * t));
            const float sMid  = 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 640.0 * t));
            const float sHigh = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 5800.0 * t));
            l[static_cast<size_t> (i)] = env * (sLow + sMid + sHigh);
            r[static_cast<size_t> (i)] = env * (0.9f * sLow + 1.05f * sMid - 0.85f * sHigh);
        }

        for (int pos = 0; pos < frames; pos += 256)
        {
            const int chunk = std::min (256, frames - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (frames * 2 + 4));
        for (int i = 0; i < frames; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (dsp::mrMultiComp::bandGainReductionDb (*fx, 0));
        out.push_back (dsp::mrMultiComp::bandGainReductionDb (*fx, 1));
        out.push_back (dsp::mrMultiComp::bandGainReductionDb (*fx, 2));
        out.push_back (fx->gainReductionDb());
        return out;
    }

    std::vector<float> renderMrMultiCompParitySuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderCase (defaultParamVector()));
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrMultiComp))
            append (renderCase (dsp::valuesFor (dsp::EffectType::mrMultiComp, p)));

        {
            auto v = defaultParamVector();
            v[dsp::mrMultiComp::bandThreshIndex (0)] = -42.0f;
            v[dsp::mrMultiComp::bandRatioIndex (0)]  = 12.0f;
            v[dsp::mrMultiComp::outputIndex]         = -6.0f;
            v[dsp::mrMultiComp::mixIndex]            = 0.0f;
            append (renderCase (v));
        }
        {
            auto v = defaultParamVector();
            v[dsp::mrMultiComp::bandSoloIndex (0)] = 1.0f;
            v[dsp::mrMultiComp::bandSoloIndex (2)] = 1.0f;
            append (renderCase (v));
        }
        {
            auto v = defaultParamVector();
            v[dsp::mrMultiComp::xoverLowIndex]       = 220.0f;
            v[dsp::mrMultiComp::xoverHighIndex]      = 3200.0f;
            v[dsp::mrMultiComp::bandThreshIndex (0)] = -30.0f;
            v[dsp::mrMultiComp::bandMakeupIndex (0)] = 3.0f;
            v[dsp::mrMultiComp::bandOnIndex (1)]     = 0.0f;
            v[dsp::mrMultiComp::outputIndex]         = -3.0f;
            v[dsp::mrMultiComp::mixIndex]            = 0.5f;
            append (renderCase (v));
        }
        return all;
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrMultiComp);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMultiComp);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrMultiComp, *it);
        REQUIRE (vals.size() == specs.size());
        for (size_t i = 0; i < specs.size(); ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();
    }

    struct CpuSample
    {
        double closedMs = 0.0;
        double openMs = 0.0;
        int blocks = 0;
    };

    CpuSample measureCpu (Studio& studio, model::Id fxId, StudioLookAndFeel& lnf)
    {
        constexpr int kBlocks = 4000;
        constexpr int kBlockSize = 256;

        auto fx = dsp::createEffect (dsp::EffectType::mrMultiComp);
        fx->prepare (48000.0, kBlockSize);
        const auto def = defaultParamVector();
        for (size_t i = 0; i < def.size(); ++i)
            fx->setParam (static_cast<int> (i), def[i]);
        fx->reset();

        std::vector<float> srcL (kBlockSize), srcR (kBlockSize);
        for (int i = 0; i < kBlockSize; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            srcL[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 90.0 * t)
                                                                      + std::sin (2.0 * std::numbers::pi * 900.0 * t)
                                                                      + std::sin (2.0 * std::numbers::pi * 5500.0 * t));
            srcR[static_cast<size_t> (i)] = 0.35f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 90.0 * t)
                                                                      + std::cos (2.0 * std::numbers::pi * 900.0 * t)
                                                                      + std::cos (2.0 * std::numbers::pi * 5500.0 * t));
        }

        auto runAudio = [&] (MrMultiCompView* openView) -> double
        {
            fx->reset();
            std::vector<float> l (kBlockSize), r (kBlockSize);
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < kBlocks; ++b)
            {
                std::copy (srcL.begin(), srcL.end(), l.begin());
                std::copy (srcR.begin(), srcR.end(), r.begin());
                fx->process (l.data(), r.data(), kBlockSize, nullptr, nullptr, 120.0);
                if (openView != nullptr && (b % 200 == 0))
                {
                    const auto snap = openView->createComponentSnapshot (openView->getLocalBounds(), false);
                    juce::ignoreUnused (snap);
                }
            }
            const auto t1 = std::chrono::steady_clock::now();
            return std::chrono::duration<double, std::milli> (t1 - t0).count();
        };

        CpuSample res;
        res.blocks = kBlocks;
        res.closedMs = runAudio (nullptr);

        MrMultiCompView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setSize (960, 508);
        view.sendLookAndFeelChange();
        res.openMs = runAudio (&view);
        return res;
    }

    float rmsOf (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        for (size_t i = from; i < to; ++i)
            sum += static_cast<double> (v[i]) * static_cast<double> (v[i]);
        return static_cast<float> (std::sqrt (sum / static_cast<double> (to - from)));
    }
}

TEST_CASE ("Mr MultiComp v5.1 static geometry, 1.5x crossover bounds, GR formatting & source invariants",
           "[ui][mrMultiComp][v51]")
{
    // 1. Exact logarithmic crossover coordinate mapping over x = 34..672 (20 Hz..20 kHz)
    CHECK (MrMultiCompView::freqToLogicalX (20.0f)    == Approx (34.0f));
    CHECK (MrMultiCompView::freqToLogicalX (20000.0f) == Approx (672.0f));
    CHECK (MrMultiCompView::freqToLogicalX (120.0f)   == Approx (199.49f).margin (0.1f));
    CHECK (MrMultiCompView::freqToLogicalX (2500.0f)  == Approx (479.94f).margin (0.1f));
    for (float hz : { 20.0f, 40.0f, 120.0f, 533.33f, 1000.0f, 2500.0f, 12000.0f, 20000.0f })
        CHECK (MrMultiCompView::logicalXToFreq (MrMultiCompView::freqToLogicalX (hz)) == Approx (hz).epsilon (1e-4f));

    // 2. Schematic LR4 band weights partition unity cleanly across the spectrum
    for (float hz : { 20.0f, 60.0f, 120.0f, 400.0f, 2500.0f, 8000.0f, 20000.0f })
    {
        const auto w = MrMultiCompView::schematicBandWeights (hz, 120.0f, 2500.0f);
        CHECK (w[0] >= 0.0f);
        CHECK (w[1] >= 0.0f);
        CHECK (w[2] >= 0.0f);
        CHECK ((w[0] + w[1] + w[2]) == Approx (1.0f).margin (1e-5f));
    }

    // 3. 1.5x crossover manual clamping boundaries & sample-rate safeguards
    CHECK (MrMultiCompView::clampManualLowHz (1000.0f, 1500.0f, 48000.0) == Approx (1000.0f));
    CHECK (MrMultiCompView::clampManualLowHz (900.0f,   800.0f, 48000.0) == Approx (800.0f / 1.5f).margin (0.05f)); // ~533.33 Hz
    CHECK (MrMultiCompView::clampManualLowHz (10.0f,   2500.0f, 48000.0) == Approx (40.0f));
    CHECK (MrMultiCompView::clampManualHighHz (1000.0f, 1000.0f, 48000.0) == Approx (1500.0f));
    CHECK (MrMultiCompView::clampManualHighHz (500.0f,   120.0f, 48000.0) == Approx (800.0f));
    CHECK (MrMultiCompView::clampManualHighHz (18000.0f, 120.0f, 48000.0) == Approx (12000.0f));
    CHECK (MrMultiCompView::clampManualHighHz (12000.0f, 120.0f, 22050.0) == Approx (22050.0f * 0.45f).margin (1.0f));

    // 4. Frequency & GR formatting + over-range clamping
    CHECK (MrMultiCompView::formatHz (120.0f)  == "120 Hz");
    CHECK (MrMultiCompView::formatHz (2500.0f) == "2.50 kHz");
    CHECK (MrMultiCompView::formatHz (3200.0f) == "3.20 kHz");

    CHECK (MrMultiCompView::grFillFraction (0.0f, false, true)   == Approx (0.0f));
    CHECK (MrMultiCompView::grFillFraction (-9.0f, false, true)  == Approx (0.5f));
    CHECK (MrMultiCompView::grFillFraction (-18.0f, false, true) == Approx (1.0f));
    CHECK (MrMultiCompView::grFillFraction (-25.0f, false, true) == Approx (1.0f)); // bar clamped only
    CHECK (MrMultiCompView::grFillFraction (-12.0f, true, true)  == Approx (0.0f)); // bypassed clears bar
    CHECK (MrMultiCompView::grFillFraction (-12.0f, false, false) == Approx (0.0f)); // band off clears bar

    CHECK (MrMultiCompView::formatGrReadout (0.0f, false, true)    == "0.0");
    CHECK (MrMultiCompView::formatGrReadout (-0.02f, false, true)  == "0.0");
    CHECK (MrMultiCompView::formatGrReadout (-6.3f, false, true)   == "-6.3");
    CHECK (MrMultiCompView::formatGrReadout (-24.5f, false, true)  == "-24.5"); // signed value preserved past -18 dB
    CHECK (MrMultiCompView::formatGrReadout (-12.0f, true, true)   == "0.0");
    CHECK (MrMultiCompView::formatGrReadout (-12.0f, false, false) == "0.0");

    // 5. Distinct band state precedence: Bypass > Dry mix > Out of solo > Dry band > Solo > active
    CHECK (MrMultiCompView::formatBandState (true,  0.0f, true,  false, false) == "Bypass");
    CHECK (MrMultiCompView::formatBandState (false, 0.0f, true,  false, false) == "Dry mix");
    CHECK (MrMultiCompView::formatBandState (false, 1.0f, true,  false, false) == "Out of solo");
    CHECK (MrMultiCompView::formatBandState (false, 1.0f, true,  true,  false) == "Dry band");
    CHECK (MrMultiCompView::formatBandState (false, 1.0f, false, false, false) == "Dry band");
    CHECK (MrMultiCompView::formatBandState (false, 1.0f, true,  true,  true)  == "Solo");
    CHECK (MrMultiCompView::formatBandState (false, 1.0f, false, false, true).isEmpty());

    // 6. Static clean-room source audit (0 juce::Colours::, 0 hardcoded hex Colour, 0 non-ASCII bytes)
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/MrMultiCompView.h", "src/app/views/MrMultiCompView.cpp" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Auditing " << rel);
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

TEST_CASE ("Mr MultiComp v5.1 DSP contract: 25 IDs, 5 presets, neutral magnitude, dry identity & all 64 Solo/On states",
           "[ui][mrMultiComp][v51]")
{
    // 1. Exact 25 parameter IDs in exact order
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMultiComp);
    REQUIRE (specs.size() == 25u);
    const std::array<const char*, 25> expectedIds {{
        "xoverLow", "xoverHigh",
        "b1Thresh", "b1Ratio", "b1Attack", "b1Release", "b1Makeup", "b1Solo", "b1On",
        "b2Thresh", "b2Ratio", "b2Attack", "b2Release", "b2Makeup", "b2Solo", "b2On",
        "b3Thresh", "b3Ratio", "b3Attack", "b3Release", "b3Makeup", "b3Solo", "b3On",
        "output", "mix"
    }};
    for (size_t i = 0; i < 25u; ++i)
        CHECK (std::string (specs[i].id) == expectedIds[i]);

    // 2. Exact 5 factory presets & zero latency
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrMultiComp);
    REQUIRE (presets.size() == 5u);
    CHECK (presets[0].id == "mrMultiCompMixControl");
    CHECK (presets[1].id == "mrMultiCompTightBass");
    CHECK (presets[2].id == "mrMultiCompVocalControl");
    CHECK (presets[3].id == "mrMultiCompDeHarsh");
    CHECK (presets[4].id == "mrMultiCompFlatNeutral");

    auto fx = dsp::createEffect (dsp::EffectType::mrMultiComp);
    REQUIRE (fx != nullptr);
    REQUIRE (fx->latencySamples() == 0);

    // 3. Neutral magnitude target +/-0.05 dB over 30 Hz..16 kHz + 1:1 with makeup still operating
    {
        fx->prepare (48000.0, 256);
        for (int b = 0; b < 3; ++b)
        {
            fx->setParam (dsp::mrMultiComp::bandRatioIndex (b), 1.0f);
            fx->setParam (dsp::mrMultiComp::bandMakeupIndex (b), 0.0f);
            fx->setParam (dsp::mrMultiComp::bandOnIndex (b), 1.0f);
            fx->setParam (dsp::mrMultiComp::bandSoloIndex (b), 0.0f);
        }
        fx->setParam (dsp::mrMultiComp::outputIndex, 0.0f);
        fx->setParam (dsp::mrMultiComp::mixIndex, 1.0f);

        for (double freq : { 30.0, 120.0, 500.0, 2500.0, 8000.0, 16000.0 })
        {
            fx->reset();
            std::vector<float> l (16000), r (16000);
            for (size_t i = 0; i < l.size(); ++i)
                l[i] = r[i] = 0.4f * static_cast<float> (std::sin (2.0 * std::numbers::pi * freq * static_cast<double> (i) / 48000.0));
            const float inRms = rmsOf (l, 8000, 16000);
            for (int pos = 0; pos < 16000; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, std::min (256, 16000 - pos), nullptr, nullptr, 120.0);
            const float outRms = rmsOf (l, 8000, 16000);
            const double diffDb = 20.0 * std::log10 (std::max (outRms, 1e-9f) / std::max (inRms, 1e-9f));
            CHECK (std::abs (diffDb) < 0.05);
            CHECK (dsp::mrMultiComp::bandGainReductionDb (*fx, 0) == Approx (0.0f).margin (1e-4f));
        }

        // At 1:1 with +6 dB Low makeup -> no GR, ~+6 dB Low gain
        fx->setParam (dsp::mrMultiComp::bandMakeupIndex (0), 6.0f);
        fx->reset();
        std::vector<float> l (16000), r (16000);
        for (size_t i = 0; i < l.size(); ++i)
            l[i] = r[i] = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 60.0 * static_cast<double> (i) / 48000.0));
        const float inRms = rmsOf (l, 8000, 16000);
        for (int pos = 0; pos < 16000; pos += 256)
            fx->process (l.data() + pos, r.data() + pos, std::min (256, 16000 - pos), nullptr, nullptr, 120.0);
        const float outRms = rmsOf (l, 8000, 16000);
        const double gainDb = 20.0 * std::log10 (outRms / inRms);
        CHECK (gainDb > 5.0);
        CHECK (dsp::mrMultiComp::bandGainReductionDb (*fx, 0) == Approx (0.0f).margin (1e-4f));
    }

    // 4. Dry identity at 0% Mix even with heavy compression and +12 dB output trim (output trims wet only!)
    {
        auto dryFx = dsp::createEffect (dsp::EffectType::mrMultiComp);
        dryFx->prepare (48000.0, 256);
        dryFx->setParam (dsp::mrMultiComp::bandThreshIndex (0), -50.0f);
        dryFx->setParam (dsp::mrMultiComp::bandRatioIndex (0), 20.0f);
        dryFx->setParam (dsp::mrMultiComp::outputIndex, 12.0f);
        dryFx->setParam (dsp::mrMultiComp::mixIndex, 0.0f);
        dryFx->reset();

        std::vector<float> l (4096), r (4096);
        for (size_t i = 0; i < l.size(); ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            l[i] = 0.5f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 70.0 * t));
            r[i] = 0.4f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 1200.0 * t));
        }
        const auto refL = l;
        const auto refR = r;
        for (int pos = 0; pos < 4096; pos += 256)
            dryFx->process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);
        for (size_t i = 0; i < l.size(); ++i)
        {
            REQUIRE (l[i] == refL[i]);
            REQUIRE (r[i] == refR[i]);
        }
        // Band detector precedes Mix: Low band STILL registers compression at 0% Mix!
        CHECK (dsp::mrMultiComp::bandGainReductionDb (*dryFx, 0) < -5.0f);
    }

    // 5. All 64 combinations of Solo (3 bits) x On (3 bits), plus silent input, hot signal, and 0/50/100% Mix
    int combos = 0;
    for (int mask = 0; mask < 64; ++mask)
    {
        auto mFx = dsp::createEffect (dsp::EffectType::mrMultiComp);
        mFx->prepare (48000.0, 256);
        for (int b = 0; b < 3; ++b)
        {
            const bool solo = ((mask >> b) & 1) != 0;
            const bool on   = ((mask >> (b + 3)) & 1) != 0;
            mFx->setParam (dsp::mrMultiComp::bandThreshIndex (b), -35.0f);
            mFx->setParam (dsp::mrMultiComp::bandRatioIndex (b), 8.0f);
            mFx->setParam (dsp::mrMultiComp::bandAttackIndex (b), 1.0f);
            mFx->setParam (dsp::mrMultiComp::bandSoloIndex (b), solo ? 1.0f : 0.0f);
            mFx->setParam (dsp::mrMultiComp::bandOnIndex (b), on ? 1.0f : 0.0f);
        }
        mFx->reset();

        std::vector<float> l (1024), r (1024);
        for (size_t i = 0; i < l.size(); ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            l[i] = r[i] = 0.6f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 70.0 * t)
                                                   + std::sin (2.0 * std::numbers::pi * 800.0 * t)
                                                   + std::sin (2.0 * std::numbers::pi * 6000.0 * t));
        }
        for (int pos = 0; pos < 1024; pos += 256)
            mFx->process (l.data() + pos, r.data() + pos, 256, nullptr, nullptr, 120.0);

        REQUIRE (std::isfinite (l.back()));
        REQUIRE (std::isfinite (r.back()));
        for (int b = 0; b < 3; ++b)
        {
            const bool on = ((mask >> (b + 3)) & 1) != 0;
            const float gr = dsp::mrMultiComp::bandGainReductionDb (*mFx, b);
            REQUIRE (std::isfinite (gr));
            if (! on)
                CHECK (gr == Approx (0.0f).margin (1e-4f));
            else
                CHECK (gr < -1.0f); // even when excluded by solo, detector still registers GR!
        }
        ++combos;
    }
    CHECK (combos == 64);

    // Silent input & hot signal (+12 dBFS) across 0/50/100% Mix
    for (float mixVal : { 0.0f, 0.5f, 1.0f })
    {
        auto hFx = dsp::createEffect (dsp::EffectType::mrMultiComp);
        hFx->prepare (48000.0, 256);
        hFx->setParam (dsp::mrMultiComp::mixIndex, mixVal);
        hFx->reset();

        std::vector<float> silL (512, 0.0f), silR (512, 0.0f);
        hFx->process (silL.data(), silR.data(), 512, nullptr, nullptr, 120.0);
        CHECK (silL.back() == 0.0f);
        CHECK (dsp::mrMultiComp::bandGainReductionDb (*hFx, 0) == 0.0f);

        std::vector<float> hotL (1024, 3.5f), hotR (1024, -3.5f);
        for (int pos = 0; pos < 1024; pos += 256)
            hFx->process (hotL.data() + pos, hotR.data() + pos, 256, nullptr, nullptr, 120.0);
        CHECK (std::isfinite (hotL.back()));
        CHECK (std::isfinite (hotR.back()));
    }
}

TEST_CASE ("Mr MultiComp v5.1 native UI: 25 controls, 1.5x splits, automation, A/B, reopen, Looks, zoom & captures",
           "[ui][mrMultiComp][v51]")
{
    const juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedBefore = setup::reducedMotionEnabled();
    const float savedScaleBefore = MrMultiCompView::loadDefaultScale();

    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("dusk-rose");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 3)
        song.mixer.resize (3);
    song.mixer[1].name = "Kick";
    const auto fxId = song.addEffect (1, "mrMultiComp");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    {
        MrMultiCompView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setSize (960, 508);
        view.sendLookAndFeelChange();

        // 1. Controls drawer exposes all 25 params
        CHECK (view.controlsDrawerParamCount() == 25);
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        view.setControlsDrawerOpen (false);
        CHECK_FALSE (view.isControlsDrawerOpen());

        // 2. Exact numeric entry for all numeric controls + invalid rejection + Mix 0..1 storage
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverLowIndex,  "220 Hz"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverHighIndex, "3.20 kHz"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::bandThreshIndex (0), juce::String::fromUTF8 ("\xE2\x88\x92") + "24.5 dB"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::bandRatioIndex (0), "4.5:1"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::bandAttackIndex (0), "15 ms"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::bandReleaseIndex (0), "0.25 s")); // 250 ms
        REQUIRE (view.commitValueText (dsp::mrMultiComp::bandMakeupIndex (0), "+3.5 dB"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::outputIndex, "-2.5 dB"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::mixIndex, "75%"));
        CHECK_FALSE (view.commitValueText (dsp::mrMultiComp::xoverLowIndex, "not-a-freq"));
        CHECK_FALSE (view.commitValueText (dsp::mrMultiComp::outputIndex, "abc"));

        CHECK (paramOrDef ("xoverLow", 120.0f)   == Approx (220.0f));
        CHECK (paramOrDef ("xoverHigh", 2500.0f) == Approx (3200.0f));
        CHECK (paramOrDef ("b1Thresh", -20.0f)   == Approx (-24.5f));
        CHECK (paramOrDef ("b1Ratio", 3.0f)      == Approx (4.5f));
        CHECK (paramOrDef ("b1Attack", 20.0f)    == Approx (15.0f));
        CHECK (paramOrDef ("b1Release", 140.0f)  == Approx (250.0f));
        CHECK (paramOrDef ("b1Makeup", 0.0f)     == Approx (3.5f));
        CHECK (paramOrDef ("output", 0.0f)       == Approx (-2.5f));
        CHECK (paramOrDef ("mix", 1.0f)          == Approx (0.75f));

        // 3. 1.5x crossover manual clamping at boundaries (800 -> Low max ~533.33 Hz; Low 1000 -> High min 1500 Hz)
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverHighIndex, "800 Hz"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverLowIndex,  "900 Hz"));
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (800.0f / 1.5f).margin (0.05f));

        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverHighIndex, "2500 Hz"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverLowIndex,  "1000 Hz"));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverHighIndex, "1200 Hz"));
        CHECK (paramOrDef ("xoverHigh", 2500.0f) == Approx (1500.0f));

        // 4. Crossover handle drag + Escape cancel + commit + undo/redo + reset
        view.resetSplitToDefault (0);
        view.resetSplitToDefault (1);
        CHECK (paramOrDef ("xoverLow", 120.0f)   == Approx (120.0f));
        CHECK (paramOrDef ("xoverHigh", 2500.0f) == Approx (2500.0f));

        view.beginSplitDrag (0);
        CHECK (view.isSplitDragging());
        view.updateSplitDragHz (320.0f);
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (320.0f));
        view.endSplitDrag (true); // Escape cancels back to 120 Hz
        CHECK_FALSE (view.isSplitDragging());
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (120.0f));

        view.beginSplitDrag (0);
        view.updateSplitDragHz (260.0f);
        view.endSplitDrag (false);
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (260.0f));
        studio.undo();
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (120.0f));
        studio.redo();
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (260.0f));

        // 5. Split handle bounds stay centered on plotted x at 100%
        const auto h0 = view.splitHandleBounds (0);
        CHECK (h0.getWidth() == 32);
        CHECK (h0.getHeight() == 63);
        CHECK (std::abs (h0.getCentreX() - juce::roundToInt (MrMultiCompView::freqToLogicalX (260.0f))) <= 1);

        // 6. Solo & On toggles + distinct band state labels + GR visibility while excluded by solo/mix
        view.setPreviewBandGr ({ -6.3f, -2.1f, -4.8f });
        view.toggleBandSwitch (0, true); // Low Solo ON
        view.toggleBandSwitch (2, true); // High Solo ON
        CHECK (view.bandStateText (0) == "Solo");
        CHECK (view.bandStateText (1) == "Out of solo");
        CHECK (view.bandStateText (2) == "Solo");
        CHECK (view.displayedBandGrDb (1) == Approx (-2.1f)); // Out of solo still displays reduction!

        view.toggleBandSwitch (1, false); // Mid On -> Off
        CHECK (view.displayedBandGrDb (1) == Approx (0.0f)); // Band Off clears GR
        view.toggleBandSwitch (0, true);  // Low Solo OFF
        view.toggleBandSwitch (2, true);  // High Solo OFF
        CHECK (view.bandStateText (1) == "Dry band");
        view.toggleBandSwitch (1, false); // Mid On -> On

        REQUIRE (view.commitValueText (dsp::mrMultiComp::mixIndex, "0%"));
        CHECK (view.bandStateText (0) == "Dry mix");
        CHECK (view.displayedBandGrDb (0) == Approx (-6.3f)); // Dry mix still displays reduction!
        REQUIRE (view.commitValueText (dsp::mrMultiComp::mixIndex, "100%"));
        view.clearPreviewBandGr();

        // 7. Automation updates plot & readouts WITHOUT feeding writes back to host e->params
        {
            const auto paramsBeforeAuto = studio.project().findEffect (fxId)->params;
            const auto laneId = studio.project().addAutomationLane (model::AutomationTarget::effectParam, 1, fxId, "xoverLow");
            if (auto* lane = studio.project().findLane (laneId))
            {
                lane->points.clear();
                lane->points.push_back ({ 0.0, 400.0f });
                lane->points.push_back ({ 4.0, 400.0f });
            }
            view.triggerTimerTickForTest();
            CHECK (studio.project().findEffect (fxId)->params == paramsBeforeAuto); // zero write-back!
            studio.project().removeAutomationLane (laneId);
        }

        // 8. A/B bank isolation, copy A->B and B->A, and restore active bank to preset
        applyPresetToEffect (studio, fxId, "mrMultiCompMixControl");
        view.selectBank (1);
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverLowIndex, "300 Hz"));
        view.selectBank (0);
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (120.0f));
        view.copyActiveBankToOther();
        view.selectBank (1);
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (120.0f));
        REQUIRE (view.commitValueText (dsp::mrMultiComp::xoverLowIndex, "450 Hz"));
        view.copyActiveBankToOther(); // B -> A
        view.selectBank (0);
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (450.0f));
        view.restoreActiveBankToPreset();
        CHECK (paramOrDef ("xoverLow", 120.0f) == Approx (120.0f));

        // 9. Reduced motion keeps scale & signed numbers intact and steps cleanly
        setup::setReducedMotionEnabled (true);
        view.setPreviewBandGr ({ -12.4f, -4.2f, -21.8f });
        for (int t = 0; t < 10; ++t)
            view.triggerTimerTickForTest();
        CHECK (view.displayedBandGrDb (2) == Approx (-21.8f));
        CHECK (MrMultiCompView::formatGrReadout (view.displayedBandGrDb (2), false, true) == "-21.8");
        setup::setReducedMotionEnabled (false);
        view.clearPreviewBandGr();

        // 10. All 14 built-in Looks + External JSON ThemeDocument + Zoom 50..200% NEVER mutate params
        const auto paramsBeforeLooks = studio.project().findEffect (fxId)->params;
        for (const auto& lk : factoryLooks())
        {
            applyLook (lk.id);
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
        }
        for (const float sc : { 0.5f, 0.69f, 0.70f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
            CHECK (view.currentScale() == Approx (sc).margin (0.015f));
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 4000);
        }
        CHECK (studio.project().findEffect (fxId)->params == paramsBeforeLooks);
        view.setSize (960, 508);

        // 11. Default scale save/load/reset persistence
        MrMultiCompView::saveDefaultScale (1.25f);
        CHECK (MrMultiCompView::loadDefaultScale() == Approx (1.25f));
        MrMultiCompView::resetDefaultScale();
        CHECK (MrMultiCompView::loadDefaultScale() == Approx (1.0f));
        MrMultiCompView::saveDefaultScale (savedScaleBefore);
    }

    // 12. Saved project recall & editor reopen + insert removal telemetry safety
    {
        REQUIRE (studio.project().findEffect (fxId) != nullptr);
        auto* e = studio.project().findEffect (fxId);
        e->params["xoverLow"]  = 185.0f;
        e->params["xoverHigh"] = 3400.0f;
        e->params["b2Solo"]    = 1.0f;
        e->params["mix"]       = 0.62f;
        const auto savedProject = studio.project(); // snapshot copy representing saved project state

        Studio reopenedStudio;
        reopenedStudio.project() = savedProject;
        reopenedStudio.changed();
        MrMultiCompView reopenedView (reopenedStudio, fxId);
        reopenedView.setLookAndFeel (&lnf);
        reopenedView.setSize (960, 508);
        CHECK (reopenedView.displayedXoverLowHz()  == Approx (185.0f));
        CHECK (reopenedView.displayedXoverHighHz() == Approx (3400.0f));
        CHECK (reopenedView.bandStateText (1) == "Solo");
        CHECK (reopenedView.bandStateText (0) == "Out of solo");

        // Remove insert while editor is alive -> must clear stale telemetry safely without crash
        auto& fxVec = reopenedStudio.project().mixer[1].effects;
        fxVec.erase (std::remove_if (fxVec.begin(), fxVec.end(),
                                     [fxId] (const model::Effect& ef) { return ef.id == fxId; }),
                     fxVec.end());
        reopenedStudio.changed();
        reopenedView.triggerTimerTickForTest();
        CHECK (reopenedView.displayedBandGrDb (0) == Approx (0.0f));
        CHECK (reopenedView.displayedBandGrDb (1) == Approx (0.0f));
        CHECK (reopenedView.displayedBandGrDb (2) == Approx (0.0f));
    }

    // 13. Optional deterministic after-capture (all 6 SVG frame targets + responsive/theme/motion QA PNGs + audio + CPU)
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRMULTICOMP_AFTER_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Contract & audio parity file
        {
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrMultiComp);
            const auto& presets = dsp::builtInPresets (dsp::EffectType::mrMultiComp);
            auto fx = dsp::createEffect (dsp::EffectType::mrMultiComp);
            std::ofstream cf (outDir / "contract.txt", std::ios::binary);
            cf << "effect=mrMultiComp\n";
            cf << "displayName=" << dsp::displayName (dsp::EffectType::mrMultiComp) << "\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::mrMultiComp) ? 1 : 0) << "\n";
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            cf << "paramCount=" << specs.size() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
                   << "|" << (specs[i].logarithmic ? 1 : 0)
                   << "|" << (specs[i].toggle ? 1 : 0)
                   << "|" << (specs[i].choices != nullptr ? specs[i].choices : "") << "\n";
            }
            cf << "presetCount=" << presets.size() << "\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::mrMultiComp, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals)
                    cf << "|" << v;
                cf << "\n";
            }
        }
        {
            const auto audio = renderMrMultiCompParitySuite();
            std::ofstream af (outDir / "audio_mrmulticomp.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (audio.data()),
                      static_cast<std::streamsize> (audio.size() * sizeof (float)));
        }

        Studio capStudio;
        auto& capSong = capStudio.project();
        if (capSong.mixer.size() < 3)
            capSong.mixer.resize (3);
        capSong.mixer[1].name = "Kick";
        const auto capFxId = capSong.addEffect (1, "mrMultiComp");
        capStudio.changed();

        auto resetDefault = [&]
        {
            if (auto* e = capSong.findEffect (capFxId))
            {
                e->params.clear();
                e->bypassed = false;
            }
            capStudio.changed();
        };

        // CPU measurement (editor closed vs open)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        {
            const auto cpu = measureCpu (capStudio, capFxId, lnf);
            std::ofstream cpuFile (outDir / "cpu.txt", std::ios::binary);
            cpuFile << std::fixed << std::setprecision (3);
            cpuFile << "blocks=" << cpu.blocks << "\n";
            cpuFile << "blockSize=256\n";
            cpuFile << "sampleRate=48000\n";
            cpuFile << "closedMs=" << cpu.closedMs << "\n";
            cpuFile << "openMs=" << cpu.openMs << "\n";
            cpuFile << "audioDurationMs=" << (cpu.blocks * 256.0 / 48.0) << "\n";
            cpuFile << "closedPctRt=" << (cpu.closedMs / (cpu.blocks * 256.0 / 48.0) * 100.0) << "\n";
            cpuFile << "openPctRt=" << (cpu.openMs / (cpu.blocks * 256.0 / 48.0) * 100.0) << "\n";
        }

        MrMultiCompView capView (capStudio, capFxId);
        capView.setLookAndFeel (&lnf);
        capView.setSize (960, 508);

        // Frame 01: Default in Dusk Rose (960x508)
        resetDefault();
        capView.clearPreviewBandGr();
        applyLook ("dusk-rose");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-01-default.png");

        // Frame 02: Vocal Low & Presence with active GR (-6.3 / -2.1 / -4.8) in Dusk Rose
        applyPresetToEffect (capStudio, capFxId, "mrMultiCompVocalControl");
        capView.setPreviewBandGr ({ -6.3f, -2.1f, -4.8f });
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-02-vocal-active-gr.png");

        // Frame 03: Tight Sub & Bass Lock in High Contrast (Low -7.7, Mid/High Dry band)
        applyPresetToEffect (capStudio, capFxId, "mrMultiCompTightBass");
        applyLook ("high-contrast");
        lnf.applyTokens();
        capView.setPreviewBandGr ({ -7.7f, 0.0f, 0.0f });
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-03-tight-bass-hc.png");

        // Frame 04: Mix Bus 3-Band Control + Low & High Solo in Paper Atelier (Mid Out of solo still showing -2.3)
        applyPresetToEffect (capStudio, capFxId, "mrMultiCompMixControl");
        if (auto* e = capSong.findEffect (capFxId))
        {
            e->params["b1Solo"] = 1.0f;
            e->params["b3Solo"] = 1.0f;
        }
        capStudio.changed();
        applyLook ("paper-atelier");
        lnf.applyTokens();
        capView.setPreviewBandGr ({ -3.0f, -2.3f, -1.2f });
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-04-two-solos-paper.png");

        // Frame 05: Mix Bus 3-Band Control at 50% (480x254) in Studio Night
        applyPresetToEffect (capStudio, capFxId, "mrMultiCompMixControl");
        applyLook ("studio-night");
        lnf.applyTokens();
        capView.setSize (480, 254);
        capView.setPreviewBandGr ({ -3.0f, -2.3f, -1.2f });
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-05-mixbus-50pct.png");
        capView.setSize (960, 508);

        // Frame 06: 0% Mix detail in Dusk Rose (Mix Bus + High Solo + 0% Mix -> Dry mix precedence, GR still visible)
        applyPresetToEffect (capStudio, capFxId, "mrMultiCompMixControl");
        if (auto* e = capSong.findEffect (capFxId))
        {
            e->params["b3Solo"] = 1.0f;
            e->params["mix"]    = 0.0f;
        }
        capStudio.changed();
        applyLook ("dusk-rose");
        lnf.applyTokens();
        capView.setPreviewBandGr ({ -3.0f, -2.3f, -1.2f });
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-06-dry-mix.png");

        // Host Bypassed state (fresh Default view so preset shows Default)
        {
            resetDefault();
            if (auto* e = capSong.findEffect (capFxId))
                e->bypassed = true;
            capStudio.changed();
            MrMultiCompView bypView (capStudio, capFxId);
            bypView.setLookAndFeel (&lnf);
            bypView.setSize (960, 508);
            bypView.setPreviewBandGr ({ -6.0f, -4.0f, -3.0f });
            bypView.sendLookAndFeelChange();
            savePng (bypView.createComponentSnapshot (bypView.getLocalBounds(), false), outDir / "actual-bypassed.png");
        }

        // Responsive zoom ladder: 50%, 69%, 70%, 125%, 150%, 200% in Dusk Rose (clean Default view)
        resetDefault();
        {
            MrMultiCompView zoomView (capStudio, capFxId);
            zoomView.setLookAndFeel (&lnf);
            zoomView.setPreviewBandGr ({ -4.5f, -2.0f, -3.2f });
            for (const auto& [pct, name] : std::array<std::pair<float, const char*>, 6> {{
                { 0.50f, "actual-50pct.png"  },
                { 0.69f, "actual-69pct.png"  },
                { 0.70f, "actual-70pct.png"  },
                { 1.25f, "actual-125pct.png" },
                { 1.50f, "actual-150pct.png" },
                { 2.00f, "actual-200pct.png" }
            }})
            {
                zoomView.setSize (juce::roundToInt (960.0f * pct), juce::roundToInt (508.0f * pct));
                zoomView.sendLookAndFeelChange();
                savePng (zoomView.createComponentSnapshot (zoomView.getLocalBounds(), false), outDir / name);
            }

            // Light Paper Atelier Default
            zoomView.setSize (960, 508);
            zoomView.clearPreviewBandGr();
            applyLook ("paper-atelier");
            lnf.applyTokens();
            zoomView.sendLookAndFeelChange();
            savePng (zoomView.createComponentSnapshot (zoomView.getLocalBounds(), false), outDir / "actual-light-paper-atelier.png");

            // High Contrast Default
            applyLook ("high-contrast");
            lnf.applyTokens();
            zoomView.sendLookAndFeelChange();
            savePng (zoomView.createComponentSnapshot (zoomView.getLocalBounds(), false), outDir / "actual-high-contrast.png");

            // Reduced Motion (with over-range -21.8 dB bar clamp + accurate signed text)
            applyLook ("dusk-rose");
            lnf.applyTokens();
            setup::setReducedMotionEnabled (true);
            zoomView.setPreviewBandGr ({ -12.4f, -4.2f, -21.8f });
            zoomView.sendLookAndFeelChange();
            savePng (zoomView.createComponentSnapshot (zoomView.getLocalBounds(), false), outDir / "actual-reduced-motion.png");
            setup::setReducedMotionEnabled (false);

            // External JSON ThemeDocument reload
            {
                const auto factoryDocs = factoryThemeDocuments();
                REQUIRE (factoryDocs.size() > 9u);
                auto customDoc = factoryDocs[9]; // High Contrast base -> guaranteed contrast pass
                customDoc.id = model::theme::generateUserThemeId();
                customDoc.name = "Cobalt Lab (JSON)";
                customDoc.colours["accent"]     = 0xff29d398u;
                customDoc.colours["accentSoft"] = 0x3329d398u;
                const auto jsonStr = model::theme::serializeThemeJson (customDoc);
                const auto parsed = model::theme::parseThemeJson (jsonStr, "cobalt-lab.mrtheme.json");
                REQUIRE (parsed.ok());
                applyThemeDocument (*parsed.theme);
                lnf.applyTokens();
                zoomView.setPreviewBandGr ({ -5.1f, -3.4f, -2.0f });
                zoomView.sendLookAndFeelChange();
                savePng (zoomView.createComponentSnapshot (zoomView.getLocalBounds(), false), outDir / "actual-external-json.png");
            }
        }
    }

    setup::setReducedMotionEnabled (savedReducedBefore);
    applyLook (savedLookBefore);
    lnf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
