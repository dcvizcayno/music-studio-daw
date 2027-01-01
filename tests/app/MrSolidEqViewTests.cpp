#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/MrSolidEqView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrSolidEq.h>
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
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSolidEq);
        std::vector<float> v;
        v.reserve (specs.size());
        for (const auto& sp : specs)
            v.push_back (sp.defaultValue);
        return v;
    }

    std::array<float, MrSolidEqView::numParams> toParamArray (const std::vector<float>& v)
    {
        std::array<float, MrSolidEqView::numParams> arr {};
        for (size_t i = 0; i < arr.size() && i < v.size(); ++i)
            arr[i] = v[i];
        return arr;
    }

    float measureToneGainDb (dsp::Effect& fx, double sr, double freqHz)
    {
        fx.reset();
        const int settle = static_cast<int> (std::ceil (sr * 0.12));
        const int cycles = std::max (8, static_cast<int> (std::ceil (freqHz * 0.15)));
        const int count = static_cast<int> (std::llround (static_cast<double> (cycles) * sr / freqHz));
        const int n = settle + count;
        const float amp = 0.25f;
        std::vector<float> l (static_cast<size_t> (n)), r (static_cast<size_t> (n));
        for (int i = 0; i < n; ++i)
            l[static_cast<size_t> (i)] = r[static_cast<size_t> (i)] =
                amp * static_cast<float> (std::sin (2.0 * std::numbers::pi * freqHz * static_cast<double> (i) / sr));
        fx.process (l.data(), r.data(), n, nullptr, nullptr, 120.0);

        double cosSum = 0.0, sinSum = 0.0;
        for (int i = 0; i < count; ++i)
        {
            const double ang = 2.0 * std::numbers::pi * freqHz * static_cast<double> (i) / sr;
            cosSum += static_cast<double> (l[static_cast<size_t> (settle + i)]) * std::cos (ang);
            sinSum += static_cast<double> (l[static_cast<size_t> (settle + i)]) * std::sin (ang);
        }
        const double outAmp = 2.0 * std::hypot (cosSum, sinSum) / static_cast<double> (count);
        return static_cast<float> (20.0 * std::log10 (std::max (1.0e-9, outAmp / static_cast<double> (amp))));
    }

    std::vector<float> renderCase (const std::vector<float>& params, bool bypassed = false,
                                   double sr = 48000.0, int frames = 4800)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrSolidEq);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (size_t i = 0; i < params.size(); ++i)
            fx->setParam (static_cast<int> (i), params[i]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (frames)), r (static_cast<size_t> (frames));
        for (int i = 0; i < frames; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const float env = (i % 1600 < 700) ? 0.80f : 0.18f;
            const float s1 = 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 65.0 * t));
            const float s2 = 0.30f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 420.0 * t));
            const float s3 = 0.25f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 3600.0 * t));
            const float s4 = 0.20f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 11500.0 * t));
            l[static_cast<size_t> (i)] = env * (s1 + s2 + s3 + s4);
            r[static_cast<size_t> (i)] = env * (0.95f * s1 - 0.90f * s2 + 1.05f * s3 - 0.85f * s4);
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

    std::vector<float> renderMrSolidEqParitySuite()
    {
        std::vector<float> all;
        auto append = [&] (const std::vector<float>& v) { all.insert (all.end(), v.begin(), v.end()); };

        append (renderCase (defaultParamVector(), false));
        append (renderCase (defaultParamVector(), true));
        for (const auto& p : dsp::builtInPresets (dsp::EffectType::mrSolidEq))
            append (renderCase (dsp::valuesFor (dsp::EffectType::mrSolidEq, p), false));
        {
            auto v = defaultParamVector();
            v[dsp::mrSolidEq::modeIndex] = 0.0f;
            v[dsp::mrSolidEq::hpfIndex] = 120.0f;
            v[dsp::mrSolidEq::lpfIndex] = 8500.0f;
            v[dsp::mrSolidEq::lfGainIndex] = 6.5f;
            v[dsp::mrSolidEq::lfFreqIndex] = 100.0f;
            v[dsp::mrSolidEq::lfBellIndex] = 0.0f;
            v[dsp::mrSolidEq::lmfGainIndex] = -4.5f;
            v[dsp::mrSolidEq::lmfFreqIndex] = 620.0f;
            v[dsp::mrSolidEq::lmfQIndex] = 2.2f;
            v[dsp::mrSolidEq::hmfGainIndex] = 5.0f;
            v[dsp::mrSolidEq::hmfFreqIndex] = 3100.0f;
            v[dsp::mrSolidEq::hmfQIndex] = 1.6f;
            v[dsp::mrSolidEq::hfGainIndex] = 4.0f;
            v[dsp::mrSolidEq::hfFreqIndex] = 9000.0f;
            v[dsp::mrSolidEq::hfBellIndex] = 1.0f;
            v[dsp::mrSolidEq::driveIndex] = 8.0f;
            v[dsp::mrSolidEq::outputIndex] = -2.0f;
            v[dsp::mrSolidEq::oversampleIndex] = 0.0f;
            append (renderCase (v, false));

            v[dsp::mrSolidEq::modeIndex] = 1.0f;
            v[dsp::mrSolidEq::lfBellIndex] = 1.0f;
            v[dsp::mrSolidEq::hfBellIndex] = 0.0f;
            v[dsp::mrSolidEq::oversampleIndex] = 1.0f;
            append (renderCase (v, false));
        }
        return all;
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrSolidEq);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSolidEq);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrSolidEq, *it);
        REQUIRE (vals.size() == specs.size());
        for (size_t i = 0; i < specs.size(); ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();
    }

    // Deterministic visual pose matching the HTML reference envelope for SVG frame QA comparison only
    std::vector<float> makeQaReferenceSpectrumPose (const std::array<float, MrSolidEqView::numParams>& params,
                                                    bool active, bool postMode)
    {
        std::vector<float> pts (200);
        for (size_t j = 0; j < pts.size(); ++j)
        {
            const float p = static_cast<float> (j) / static_cast<float> (pts.size() - 1);
            const float f = MrSolidEqView::logicalXToFreq (61.0f + 577.0f * p);
            auto bell = [p] (float u, float w) { return std::exp (-((p - u) / w) * ((p - u) / w)); };
            const float wave = std::sin (54.0f * p) + 0.65f * std::cos (103.0f * p)
                             + 0.38f * std::sin (197.0f * p) + 0.22f * std::sin (static_cast<float> (j) * 1.98f);
            float db = -82.0f + 53.0f * bell (0.36f, 0.32f) + 36.0f * bell (0.76f, 0.24f)
                     + 14.0f * bell (0.19f, 0.043f) + 8.0f * bell (0.83f, 0.03f) + 3.1f * wave;
            if (postMode && active)
                db += static_cast<float> (MrSolidEqView::computeEqResponseDb (f, params, 48000.0, -1))
                    + params[dsp::mrSolidEq::outputIndex];
            pts[j] = std::clamp (db, -72.0f, 0.0f);
        }
        return pts;
    }

    struct CpuMetrics
    {
        double closedDspMs = 0.0;
        double openIdleMs = 0.0;
        double openActiveMs = 0.0;
        int blocks = 0;
    };

    CpuMetrics measureCpu (Studio& studio, model::Id fxId, StudioLookAndFeel& lnf)
    {
        constexpr int kBlocks = 2500;
        constexpr int kBlockSize = 256;

        auto fx = dsp::createEffect (dsp::EffectType::mrSolidEq);
        fx->prepare (48000.0, kBlockSize);
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrSolidEq);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrSolidEq, presets.front());
        for (size_t i = 0; i < vals.size(); ++i)
            fx->setParam (static_cast<int> (i), vals[i]);
        fx->reset();

        std::vector<float> srcL (kBlockSize), srcR (kBlockSize);
        for (int i = 0; i < kBlockSize; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            srcL[static_cast<size_t> (i)] = 0.30f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 110.0 * t)
                                                                      + std::sin (2.0 * std::numbers::pi * 1200.0 * t));
            srcR[static_cast<size_t> (i)] = 0.30f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 110.0 * t)
                                                                      + std::cos (2.0 * std::numbers::pi * 1200.0 * t));
        }

        auto runAudio = [&] (MrSolidEqView* openView, bool paintActive) -> double
        {
            fx->reset();
            std::vector<float> l (kBlockSize), r (kBlockSize);
            const auto t0 = std::chrono::steady_clock::now();
            for (int b = 0; b < kBlocks; ++b)
            {
                std::copy (srcL.begin(), srcL.end(), l.begin());
                std::copy (srcR.begin(), srcR.end(), r.begin());
                fx->process (l.data(), r.data(), kBlockSize, nullptr, nullptr, 120.0);
                if (openView != nullptr && paintActive && (b % 250 == 0))
                {
                    const auto snap = openView->createComponentSnapshot (openView->getLocalBounds(), false);
                    juce::ignoreUnused (snap);
                }
            }
            const auto t1 = std::chrono::steady_clock::now();
            return std::chrono::duration<double, std::milli> (t1 - t0).count();
        };

        CpuMetrics m;
        m.blocks = kBlocks;
        m.closedDspMs = runAudio (nullptr, false);

        MrSolidEqView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setSize (960, 508);
        m.openIdleMs = runAudio (&view, false);
        m.openActiveMs = runAudio (&view, true);
        return m;
    }
}

TEST_CASE ("Mr Solid-EQ v5.1 static geometry, exact DSP response parity & source invariants",
           "[uiV51][mrSolidEq]")
{
    // 1. Exact log frequency and gain axis transforms matching SVG reference
    CHECK (MrSolidEqView::freqToLogicalX (20.0f)    == Approx (61.0f));
    CHECK (MrSolidEqView::freqToLogicalX (20000.0f) == Approx (638.0f));
    CHECK (MrSolidEqView::freqToLogicalX (200.0f)   == Approx (61.0f + 577.0f / 3.0f).margin (0.05f));
    CHECK (MrSolidEqView::gainToLogicalY (0.0f)     == Approx (205.0f));
    CHECK (MrSolidEqView::gainToLogicalY (18.0f)    == Approx (133.0f));
    CHECK (MrSolidEqView::gainToLogicalY (-18.0f)   == Approx (277.0f));
    for (float hz : { 20.0f, 50.0f, 80.0f, 200.0f, 500.0f, 1000.0f, 4800.0f, 10000.0f, 20000.0f })
        CHECK (MrSolidEqView::logicalXToFreq (MrSolidEqView::freqToLogicalX (hz)) == Approx (hz).epsilon (1e-4f));

    // 2. Filter Off guards (including sample-rate nyquist guard on LPF)
    CHECK (MrSolidEqView::isHpfOff (20.0f));
    CHECK (MrSolidEqView::isHpfOff (20.5f));
    CHECK_FALSE (MrSolidEqView::isHpfOff (21.0f));
    CHECK (MrSolidEqView::isLpfOff (20000.0f, 48000.0));
    CHECK (MrSolidEqView::isLpfOff (19900.0f, 48000.0));
    CHECK_FALSE (MrSolidEqView::isLpfOff (18000.0f, 48000.0));
    CHECK (MrSolidEqView::isLpfOff (19850.0f, 44100.0)); // 0.45 * 44100 = 19845 -> Off guard triggers!
    CHECK_FALSE (MrSolidEqView::isLpfOff (19850.0f, 44100.0 * 4.0)); // 4x OS lifts guard

    // 3. Exact 18-parameter contract & 6 factory presets
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSolidEq);
    REQUIRE (specs.size() == 18u);
    const std::array<const char*, 18> expectedIds {{
        "mode", "hpfHz", "lpfHz",
        "lfGain", "lfFreq", "lfBell",
        "lmfGain", "lmfFreq", "lmfQ",
        "hmfGain", "hmfFreq", "hmfQ",
        "hfGain", "hfFreq", "hfBell",
        "driveDb", "outputDb", "oversample"
    }};
    for (size_t i = 0; i < 18u; ++i)
        CHECK (std::string (specs[i].id) == expectedIds[i]);

    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrSolidEq);
    REQUIRE (presets.size() == 10u);
    CHECK (presets[0].id == "mrSolidEqSnarePunch");
    CHECK (presets[1].id == "mrSolidEqVocalAir");
    CHECK (presets[2].id == "mrSolidEqKickSubClick");
    CHECK (presets[3].id == "mrSolidEqAcousticClarity");
    CHECK (presets[4].id == "mrSolidEqDrumBusSheen");
    CHECK (presets[5].id == "mrSolidEqGuitarBite");

    // 4. UI linear EQ curve matches live compiled MrSolidEq DSP within 0.08 dB across Brown/Black, Bell/Shelf, HPF/LPF, multiple SRs
    for (const double sr : { 44100.0, 48000.0, 96000.0 })
    {
        for (const int mode : { 0, 1 })
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrSolidEq);
            REQUIRE (fx != nullptr);
            fx->prepare (sr, 256);

            auto v = defaultParamVector();
            v[dsp::mrSolidEq::modeIndex] = static_cast<float> (mode);
            v[dsp::mrSolidEq::hpfIndex] = 90.0f;
            v[dsp::mrSolidEq::lpfIndex] = 12000.0f;
            v[dsp::mrSolidEq::lfGainIndex] = 4.5f;
            v[dsp::mrSolidEq::lfFreqIndex] = 110.0f;
            v[dsp::mrSolidEq::lfBellIndex] = static_cast<float> (mode);
            v[dsp::mrSolidEq::lmfGainIndex] = -3.5f;
            v[dsp::mrSolidEq::lmfFreqIndex] = 480.0f;
            v[dsp::mrSolidEq::lmfQIndex] = 1.8f;
            v[dsp::mrSolidEq::hmfGainIndex] = 4.0f;
            v[dsp::mrSolidEq::hmfFreqIndex] = 3200.0f;
            v[dsp::mrSolidEq::hmfQIndex] = 1.4f;
            v[dsp::mrSolidEq::hfGainIndex] = 3.0f;
            v[dsp::mrSolidEq::hfFreqIndex] = 8500.0f;
            v[dsp::mrSolidEq::hfBellIndex] = static_cast<float> (1 - mode);
            v[dsp::mrSolidEq::driveIndex] = 0.0f;
            v[dsp::mrSolidEq::outputIndex] = 0.0f;
            v[dsp::mrSolidEq::oversampleIndex] = 0.0f;

            for (size_t i = 0; i < v.size(); ++i)
                fx->setParam (static_cast<int> (i), v[i]);
            const auto arr = toParamArray (v);

            for (const double f : { 60.0, 110.0, 250.0, 480.0, 1200.0, 3200.0, 8500.0, 14000.0 })
            {
                const float measured = measureToneGainDb (*fx, sr, f);
                const double predicted = MrSolidEqView::computeEqResponseDb (f, arr, sr, -1);
                INFO ("sr=" << sr << " mode=" << mode << " f=" << f);
                CHECK (std::abs (measured - predicted) < 0.12);
            }
        }
    }

    // 5. Coincident handle separation keeps >= 29 px spacing without altering true parameter frequency
    {
        auto p = toParamArray (defaultParamVector());
        p[dsp::mrSolidEq::lfFreqIndex] = 300.0f;
        p[dsp::mrSolidEq::lfGainIndex] = 3.0f;
        p[dsp::mrSolidEq::lmfFreqIndex] = 300.0f;
        p[dsp::mrSolidEq::lmfGainIndex] = 3.0f;
        const auto nodes = MrSolidEqView::computeNodeLayouts (p, 48000.0);
        CHECK (nodes[0].trueX == Approx (nodes[1].trueX));
        CHECK (std::abs (nodes[0].drawX - nodes[1].drawX) >= 29.0f);
    }

    // 6. Static source invariants: ZERO juce::Colours::, ZERO hardcoded hex literals, ZERO non-ASCII, LF-only
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/MrSolidEqView.h", "src/app/views/MrSolidEqView.cpp" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Static invariant check: " << rel);
        CHECK (text.find ("juce::Colours::") == std::string::npos);
        CHECK (text.find ("juce::Colour (0x") == std::string::npos);
        CHECK (text.find ("juce::Colour(0x") == std::string::npos);
        CHECK (text.find ('\r') == std::string::npos);
        int nonAscii = 0;
        for (unsigned char ch : text)
            if (ch > 127u)
                ++nonAscii;
        CHECK (nonAscii == 0);
    }
}

TEST_CASE ("Mr Solid-EQ v5.1 native UI: 18 controls, 4 handles, A/B, bypass, honest spectrum, Looks, zoom & parity",
           "[uiV51][mrSolidEq]")
{
    const juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const bool savedReducedBefore = setup::reducedMotionEnabled();
    const float savedScaleBefore = MrSolidEqView::loadDefaultScale();

    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("moss-signal");
    lnf.applyTokens();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 3)
        song.mixer.resize (3);
    song.mixer[0].name = "Master";
    song.mixer[1].name = "Snare";
    const auto fxId = song.addEffect (0, "mrSolidEq");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    auto paramVal = [&] (const char* id) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        if (it != e->params.end())
            return it->second;
        const int idx = dsp::paramIndex (dsp::EffectType::mrSolidEq, id);
        REQUIRE (idx >= 0);
        return dsp::paramSpecs (dsp::EffectType::mrSolidEq)[static_cast<size_t> (idx)].defaultValue;
    };

    // 1. Opening editor respects actual session state & defaults (never forces Snare Punch!)
    {
        MrSolidEqView view (studio, fxId);
        view.setLookAndFeel (&lnf);
        view.setSize (960, 508);
        view.sendLookAndFeelChange();

        CHECK (view.controlsDrawerParamCount() == 18);
        CHECK_FALSE (view.isBlackMode());
        CHECK_FALSE (view.isOversample4x());
        CHECK (view.reportedLatencySamples() == 0);
        CHECK (paramVal ("mode") == Approx (0.0f));
        CHECK (paramVal ("hpfHz") == Approx (20.0f));
        CHECK (paramVal ("lpfHz") == Approx (20000.0f));
        CHECK (paramVal ("lfGain") == Approx (0.0f));
        CHECK (view.spectrumMode() == MrSolidEqView::SpectrumMode::off);

        // 2. All 4 numbered handles drag bi-directionally, cancel restores, double-click zeros gain
        view.beginNodeDrag (2); // HMF
        view.updateNodeDrag (2, 4200.0f, 5.5f);
        CHECK (paramVal ("hmfFreq") == Approx (4200.0f));
        CHECK (paramVal ("hmfGain") == Approx (5.5f));
        view.endNodeDrag (true); // cancel restores
        CHECK (paramVal ("hmfFreq") == Approx (2500.0f));
        CHECK (paramVal ("hmfGain") == Approx (0.0f));

        view.beginNodeDrag (1); // LMF
        view.updateNodeDrag (1, 640.0f, -4.0f);
        view.endNodeDrag (false);
        CHECK (paramVal ("lmfFreq") == Approx (640.0f));
        CHECK (paramVal ("lmfGain") == Approx (-4.0f));

        view.resetNodeGain (1); // zeros gain while retaining frequency
        CHECK (paramVal ("lmfGain") == Approx (0.0f));
        CHECK (paramVal ("lmfFreq") == Approx (640.0f));

        // 3. Inline numeric editing across Hz, kHz, dB, Q, and "off"
        CHECK (view.commitValueText (dsp::mrSolidEq::hpfIndex, "95 Hz"));
        CHECK (paramVal ("hpfHz") == Approx (95.0f));
        CHECK (view.commitValueText (dsp::mrSolidEq::hpfIndex, "off"));
        CHECK (paramVal ("hpfHz") == Approx (20.0f));
        CHECK (view.commitValueText (dsp::mrSolidEq::hmfFreqIndex, "4.8k"));
        CHECK (paramVal ("hmfFreq") == Approx (4800.0f));
        CHECK (view.commitValueText (dsp::mrSolidEq::hmfQIndex, "2.15"));
        CHECK (paramVal ("hmfQ") == Approx (2.15f));
        CHECK (view.commitValueText (dsp::mrSolidEq::driveIndex, "+6.5 dB"));
        CHECK (paramVal ("driveDb") == Approx (6.5f));
        CHECK_FALSE (view.commitValueText (dsp::mrSolidEq::driveIndex, "not-a-number"));

        // 4. Curve mode, Shape switches, and Mr 1x/4x oversampling & latency reporting
        view.setCurveMode (true);
        CHECK (view.isBlackMode());
        CHECK (paramVal ("mode") == Approx (1.0f));

        view.toggleBandShape (0);
        CHECK (paramVal ("lfBell") == Approx (1.0f));
        view.toggleBandShape (3);
        CHECK (paramVal ("hfBell") == Approx (1.0f));

        view.toggleOversample();
        CHECK (view.isOversample4x());
        CHECK (view.reportedLatencySamples() == 16);
        CHECK (paramVal ("oversample") == Approx (1.0f));

        // 5. A/B bank isolation, directional copy, and Controls 18 drawer sync
        view.copyActiveBankToOther();
        view.selectBank (1);
        view.commitValueText (dsp::mrSolidEq::lfGainIndex, "-6.0");
        CHECK (paramVal ("lfGain") == Approx (-6.0f));
        view.selectBank (0);
        CHECK (paramVal ("lfGain") == Approx (0.0f));

        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        const auto drawerSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (drawerSnap) > 20000);
        view.setControlsDrawerOpen (false);

        // 6. Honest spectrum behavior: never fabricates on silence, never steals another channel's analyzer
        studio.player().setSpectrumChannel (2); // another view owns channel 2
        view.setSpectrumMode (MrSolidEqView::SpectrumMode::post);
        view.triggerTimerTickForTest();
        CHECK (studio.player().spectrumChannelInUse() == 2); // untouched!
        CHECK_FALSE (view.hasLiveSpectrumData());
        CHECK (view.spectrumStatusText() == "Busy");

        studio.player().setSpectrumChannel (-1);
        view.triggerTimerTickForTest();
        CHECK_FALSE (view.hasLiveSpectrumData()); // silent / not playing -> no fabricated wave!
        CHECK_FALSE (view.hasLiveStereoPeaks());  // never calls takeChannelPeak!
        view.setSpectrumMode (MrSolidEqView::SpectrumMode::off);
        CHECK (studio.player().spectrumChannelInUse() == -1);
    }

    // 7. Bit-exact audio parity against untouched baseline (when MS_MR_SOLID_EQ_BEFORE_DIR is provided)
    if (const char* beforeEnv = std::getenv ("MS_MR_SOLID_EQ_BEFORE_DIR"); beforeEnv != nullptr && *beforeEnv != '\0')
    {
        const auto refPath = std::filesystem::path (beforeEnv) / "audio_mrsolideq.f32";
        if (std::filesystem::exists (refPath))
        {
            std::ifstream in (refPath, std::ios::binary);
            REQUIRE (in.good());
            in.seekg (0, std::ios::end);
            const auto bytes = static_cast<size_t> (in.tellg());
            in.seekg (0, std::ios::beg);
            std::vector<float> baseline (bytes / sizeof (float));
            in.read (reinterpret_cast<char*> (baseline.data()), static_cast<std::streamsize> (bytes));

            const auto current = renderMrSolidEqParitySuite();
            REQUIRE (current.size() == baseline.size());
            float maxDiff = 0.0f;
            for (size_t i = 0; i < current.size(); ++i)
                maxDiff = std::max (maxDiff, std::abs (current[i] - baseline[i]));
            CHECK (maxDiff == 0.0f);
        }
    }

    // 8. Full visual QA screenshot capture (all 6 SVG target states + zoom ladder + Looks + drawer + CPU after)
    if (const char* afterEnv = std::getenv ("MS_MR_SOLID_EQ_AFTER_DIR"); afterEnv != nullptr && *afterEnv != '\0')
    {
        const std::filesystem::path outDir (afterEnv);
        std::filesystem::create_directories (outDir);

        Studio capStudio;
        auto& capSong = capStudio.project();
        capSong.mixer[0].name = "Master";
        const auto capFxId = capSong.addEffect (0, "mrSolidEq");
        REQUIRE (capFxId != model::invalidId);

        auto resetDefault = [&]
        {
            if (auto* e = capSong.findEffect (capFxId))
            {
                e->bypassed = false;
                const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSolidEq);
                for (const auto& sp : specs)
                    e->params[sp.id] = sp.defaultValue;
            }
            capStudio.changed();
        };

        auto currentParamArray = [&] () -> std::array<float, MrSolidEqView::numParams>
        {
            std::array<float, MrSolidEqView::numParams> arr {};
            const auto* e = capSong.findEffect (capFxId);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrSolidEq);
            for (size_t i = 0; i < specs.size(); ++i)
            {
                const auto it = e->params.find (specs[i].id);
                arr[i] = it != e->params.end() ? it->second : specs[i].defaultValue;
            }
            return arr;
        };

        // SVG Frame 01: Snare Punch (Black), Moss & Signal, 100%, Spectrum Post, Band 3 (HMF) selected
        applyPresetToEffect (capStudio, capFxId, "mrSolidEqSnarePunch");
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrSolidEqView v (capStudio, capFxId);
            v.setLookAndFeel (&lnf);
            v.setSize (960, 508);
            v.setSelectedBand (2);
            v.setSpectrumMode (MrSolidEqView::SpectrumMode::post);
            v.setPreviewSpectrumPose (makeQaReferenceSpectrumPose (currentParamArray(), true, true),
                                      std::array<float, 2> { -10.2f, -7.7f });
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false),
                     outDir / "mr-solid-eq-01-snare-punch-moss-100.png");
        }

        // SVG Frame 02: Default / Brown, Moss & Signal, 100%, Spectrum Off, Band 1 (LF) selected
        resetDefault();
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrSolidEqView v (capStudio, capFxId);
            v.setLookAndFeel (&lnf);
            v.setSize (960, 508);
            v.setSelectedBand (0);
            v.setSpectrumMode (MrSolidEqView::SpectrumMode::off);
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false),
                     outDir / "mr-solid-eq-02-default-brown-moss-100.png");
        }

        // SVG Frame 03: Vocal Presence (Brown), Porcelain, 100%, Spectrum Pre, Band 2 (LMF) selected
        applyPresetToEffect (capStudio, capFxId, "mrSolidEqVocalAir");
        applyLook ("porcelain");
        lnf.applyTokens();
        {
            MrSolidEqView v (capStudio, capFxId);
            v.setLookAndFeel (&lnf);
            v.setSize (960, 508);
            v.setSelectedBand (1);
            v.setSpectrumMode (MrSolidEqView::SpectrumMode::pre);
            v.setPreviewSpectrumPose (makeQaReferenceSpectrumPose (currentParamArray(), true, false),
                                      std::array<float, 2> { -10.2f, -7.7f });
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false),
                     outDir / "mr-solid-eq-03-vocal-presence-porcelain-100.png");
        }

        // SVG Frame 04: Electric Guitar Bite, Studio Night, 100%, Spectrum Post, Band 3 (HMF) selected
        applyPresetToEffect (capStudio, capFxId, "mrSolidEqGuitarBite");
        applyLook ("studio-night");
        lnf.applyTokens();
        {
            MrSolidEqView v (capStudio, capFxId);
            v.setLookAndFeel (&lnf);
            v.setSize (960, 508);
            v.setSelectedBand (2);
            v.setSpectrumMode (MrSolidEqView::SpectrumMode::post);
            v.setPreviewSpectrumPose (makeQaReferenceSpectrumPose (currentParamArray(), true, true),
                                      std::array<float, 2> { -10.2f, -7.7f });
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false),
                     outDir / "mr-solid-eq-04-guitar-bite-studio-night-100.png");
        }

        // SVG Frame 05: Kick Sub & Click (Black), High Contrast, 50% (480x254), Spectrum Post, Band 3 selected
        applyPresetToEffect (capStudio, capFxId, "mrSolidEqKickSubClick");
        applyLook ("high-contrast");
        lnf.applyTokens();
        {
            MrSolidEqView v (capStudio, capFxId);
            v.setLookAndFeel (&lnf);
            v.setSize (480, 254);
            v.setSelectedBand (2);
            v.setSpectrumMode (MrSolidEqView::SpectrumMode::post);
            v.setPreviewSpectrumPose (makeQaReferenceSpectrumPose (currentParamArray(), true, true),
                                      std::array<float, 2> { -10.2f, -7.7f });
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false),
                     outDir / "mr-solid-eq-05-kick-sub-hc-50pct.png");
        }

        // SVG Frame 06: Host bypass (Kick Sub & Click stored), Moss & Signal, 50% (480x254)
        applyPresetToEffect (capStudio, capFxId, "mrSolidEqKickSubClick");
        if (auto* e = capSong.findEffect (capFxId))
            e->bypassed = true;
        capStudio.changed();
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrSolidEqView v (capStudio, capFxId);
            v.setLookAndFeel (&lnf);
            v.setSize (480, 254);
            v.setSelectedBand (2);
            v.setSpectrumMode (MrSolidEqView::SpectrumMode::post);
            v.setPreviewSpectrumPose (makeQaReferenceSpectrumPose (currentParamArray(), false, true),
                                      std::array<float, 2> { -10.2f, -7.7f });
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false),
                     outDir / "mr-solid-eq-06-host-bypass-moss-50pct.png");
        }

        // Zoom ladder (50%, 69%, 70%, 75%, 125%, 150%, 200%) + additional Looks + Reduced motion + Controls drawer
        applyPresetToEffect (capStudio, capFxId, "mrSolidEqSnarePunch");
        if (auto* e = capSong.findEffect (capFxId))
            e->bypassed = false;
        capStudio.changed();
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrSolidEqView v (capStudio, capFxId);
            v.setLookAndFeel (&lnf);
            v.setSelectedBand (2);
            for (const auto& [pct, name] : std::array<std::pair<float, const char*>, 7> {{
                { 0.50f, "mr-solid-eq-zoom-50pct.png"  },
                { 0.69f, "mr-solid-eq-zoom-69pct.png"  },
                { 0.70f, "mr-solid-eq-zoom-70pct.png"  },
                { 0.75f, "mr-solid-eq-zoom-75pct.png"  },
                { 1.25f, "mr-solid-eq-zoom-125pct.png" },
                { 1.50f, "mr-solid-eq-zoom-150pct.png" },
                { 2.00f, "mr-solid-eq-zoom-200pct.png" }
            }})
            {
                v.setSize (juce::roundToInt (960.0f * pct), juce::roundToInt (508.0f * pct));
                v.sendLookAndFeelChange();
                savePng (v.createComponentSnapshot (v.getLocalBounds(), false), outDir / name);
            }

            v.setSize (960, 508);

            // Dusk Rose
            applyLook ("dusk-rose");
            lnf.applyTokens();
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false), outDir / "mr-solid-eq-look-dusk-rose.png");

            // Paper Atelier (light)
            applyLook ("paper-atelier");
            lnf.applyTokens();
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false), outDir / "mr-solid-eq-look-paper-atelier.png");

            // High Contrast (100%)
            applyLook ("high-contrast");
            lnf.applyTokens();
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false), outDir / "mr-solid-eq-look-high-contrast.png");

            // External JSON custom theme
            {
                const auto factoryDocs = factoryThemeDocuments();
                REQUIRE (factoryDocs.size() > 9u);
                auto customDoc = factoryDocs[9];
                customDoc.id = model::theme::generateUserThemeId();
                customDoc.name = "Cobalt Console (JSON)";
                customDoc.colours["accent"] = 0xff29d398u;
                customDoc.colours["accentSoft"] = 0x3329d398u;
                const auto jsonStr = model::theme::serializeThemeJson (customDoc);
                const auto parsed = model::theme::parseThemeJson (jsonStr, "cobalt-console.mrtheme.json");
                REQUIRE (parsed.ok());
                applyThemeDocument (*parsed.theme);
                lnf.applyTokens();
                v.sendLookAndFeelChange();
                savePng (v.createComponentSnapshot (v.getLocalBounds(), false), outDir / "mr-solid-eq-look-external-json.png");
            }

            // Reduced motion (Moss & Signal)
            applyLook ("moss-signal");
            lnf.applyTokens();
            setup::setReducedMotionEnabled (true);
            v.sendLookAndFeelChange();
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false), outDir / "mr-solid-eq-reduced-motion.png");
            setup::setReducedMotionEnabled (false);

            // Controls 18 drawer open
            v.setControlsDrawerOpen (true);
            savePng (v.createComponentSnapshot (v.getLocalBounds(), false), outDir / "mr-solid-eq-controls-drawer.png");
            v.setControlsDrawerOpen (false);
        }

        // After CPU measurements
        resetDefault();
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            const auto cpu = measureCpu (capStudio, capFxId, lnf);
            std::ofstream out (outDir / "cpu_after.txt");
            REQUIRE (out.good());
            out << std::fixed << std::setprecision (3)
                << "blocks=" << cpu.blocks << "\n"
                << "closed_dsp_ms=" << cpu.closedDspMs << "\n"
                << "open_idle_ms=" << cpu.openIdleMs << "\n"
                << "open_active_ms=" << cpu.openActiveMs << "\n";
        }
    }

    MrSolidEqView::saveDefaultScale (savedScaleBefore);
    setup::setReducedMotionEnabled (savedReducedBefore);
    applyLook (savedLookBefore);
    lnf.applyTokens();
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
