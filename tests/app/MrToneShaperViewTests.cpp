#include <EffectPresets.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/MrToneShaperView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrToneEq.h>
#include <ms/dsp/MrToneShaper.h>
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

    std::vector<float> renderToneShaperDeterministic (const std::array<float, 3>& p, double sr = 48000.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrToneShaper);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (int i = 0; i < 3; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800; // 100 ms
        std::vector<float> l (total), r (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            l[static_cast<size_t> (i)] = static_cast<float> (
                0.08 * std::sin (2.0 * std::numbers::pi * 90.0 * t)
              + 0.08 * std::sin (2.0 * std::numbers::pi * 185.0 * t)
              + 0.07 * std::sin (2.0 * std::numbers::pi * 1000.0 * t)
              + 0.06 * std::sin (2.0 * std::numbers::pi * 8000.0 * t));
            r[static_cast<size_t> (i)] = static_cast<float> (
                0.07 * std::cos (2.0 * std::numbers::pi * 110.0 * t)
              + 0.08 * std::sin (2.0 * std::numbers::pi * 240.0 * t)
              + 0.06 * std::cos (2.0 * std::numbers::pi * 2400.0 * t)
              + 0.05 * std::sin (2.0 * std::numbers::pi * 12000.0 * t));
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        return out;
    }

    std::vector<float> renderMrToneEqSanity (double sr = 48000.0)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrToneEq);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneEq);
        for (size_t i = 0; i < specs.size(); ++i)
            fx->setParam (static_cast<int> (i), specs[i].defaultValue);
        if (specs.size() >= 2)
            fx->setParam (0, 3.0f);
        fx->reset();

        constexpr int total = 2400;
        std::vector<float> l (total), r (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            l[static_cast<size_t> (i)] = static_cast<float> (0.12 * std::sin (2.0 * std::numbers::pi * 440.0 * t));
            r[static_cast<size_t> (i)] = static_cast<float> (0.12 * std::cos (2.0 * std::numbers::pi * 3000.0 * t));
        }
        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }
        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        return out;
    }

    std::vector<float> buildCanonicalAudioSuite()
    {
        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };

        append (renderToneShaperDeterministic ({ 0.0f, 0.0f, 0.0f }, 48000.0));
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrToneShaper);
        REQUIRE (presets.size() == 6u);
        for (const auto& p : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrToneShaper, p);
            REQUIRE (vals.size() == 3u);
            append (renderToneShaperDeterministic ({ vals[0], vals[1], vals[2] }, 48000.0));
        }
        append (renderToneShaperDeterministic ({  10.0f,  10.0f,   0.0f }, 48000.0));
        append (renderToneShaperDeterministic ({ -10.0f, -10.0f,   0.0f }, 48000.0));
        append (renderToneShaperDeterministic ({   6.0f,  -4.0f,  12.0f }, 48000.0));
        append (renderToneShaperDeterministic ({  -6.0f,   4.0f, -12.0f }, 48000.0));
        append (renderToneShaperDeterministic ({   0.0f,   0.0f,  18.0f }, 48000.0));
        append (renderToneShaperDeterministic ({   0.0f,   0.0f, -18.0f }, 48000.0));
        append (renderToneShaperDeterministic ({   0.0f,   0.0f,   0.0f }, 44100.0));
        append (renderMrToneEqSanity (48000.0));
        return allAudio;
    }

    /** Measures settled native DSP gain in dB at frequency `freqHz` using exact integer-cycle quadrature
        after settling glides (> 100 ms) and biquad transients. Keeps linear amplitude <= 0.05 to stay
        strictly inside the linear clamp [-16, +16] even at extreme +30 dB total gain. */
    double measureSettledNativeDb (double sr, float tone, float body, float outputDb, double freqHz)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrToneShaper);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 512);
        fx->setParam (dsp::mrToneShaper::toneIndex, tone);
        fx->setParam (dsp::mrToneShaper::bodyIndex, body);
        fx->setParam (dsp::mrToneShaper::outputIndex, outputDb);

        // Settle 6 ms filter glides + 5 ms output glide (> 120 ms silence/warmup)
        const int settleSamples = static_cast<int> (std::ceil (sr * 0.14));
        const double cycles = std::max (8.0, std::round (freqHz * 0.06));
        const int measSamples = std::max (256, static_cast<int> (std::round (cycles * sr / freqHz)));
        const double exactFreq = cycles * sr / static_cast<double> (measSamples);
        const int total = settleSamples + measSamples;

        constexpr double amp = 0.05;
        std::vector<float> l (static_cast<size_t> (total)), r (static_cast<size_t> (total));
        for (int i = 0; i < total; ++i)
        {
            const float x = static_cast<float> (amp * std::sin (2.0 * std::numbers::pi * exactFreq * static_cast<double> (i) / sr));
            l[static_cast<size_t> (i)] = x;
            r[static_cast<size_t> (i)] = x;
        }

        for (int pos = 0; pos < total; pos += 512)
        {
            const int chunk = std::min (512, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        double cosSum = 0.0, sinSum = 0.0;
        for (int i = 0; i < measSamples; ++i)
        {
            const double ang = 2.0 * std::numbers::pi * exactFreq * static_cast<double> (settleSamples + i) / sr;
            const double y = static_cast<double> (l[static_cast<size_t> (settleSamples + i)]);
            cosSum += y * std::cos (ang);
            sinSum += y * std::sin (ang);
        }
        const double measuredAmp = 2.0 * std::hypot (cosSum, sinSum) / static_cast<double> (measSamples);
        return 20.0 * std::log10 (std::max (1.0e-12, measuredAmp / amp));
    }

    double measureDspMs (int blocks = 1000)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrToneShaper);
        fx->prepare (48000.0, 256);
        fx->setParam (dsp::mrToneShaper::toneIndex, 3.2f);
        fx->setParam (dsp::mrToneShaper::bodyIndex, -1.5f);
        fx->setParam (dsp::mrToneShaper::outputIndex, 0.5f);
        std::vector<float> l (256, 0.1f), r (256, -0.1f);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < blocks; ++i)
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli> (t1 - t0).count();
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrToneShaper);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        for (const auto& [k, v] : it->params)
            e->params[k] = v;
        studio.changed();
    }

    void resetToDefault (Studio& studio, model::Id fxId)
    {
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params["tone"] = 0.0f;
        e->params["body"] = 0.0f;
        e->params["outputDb"] = 0.0f;
        e->bypassed = false;
        studio.changed();
    }
}

TEST_CASE ("Mr Tone Shaper v5.1 contract, 5-sample-rate DSP curve parity, UI interactions, Looks, presets and captures", "[ui][mrToneShaper]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const float savedScaleBefore = MrToneShaperView::loadDefaultScale();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Static clean-room source invariants: zero juce::Colours::, zero hardcoded hex, zero non-ASCII, LF line endings
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/app/views/MrToneShaperView.h", "src/app/views/MrToneShaperView.cpp" })
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Auditing file: " << rel);
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
            CHECK (text.find ('\r') == std::string::npos);
            int nonAscii = 0;
            for (const unsigned char ch : text)
                if (ch > 127u)
                    ++nonAscii;
            CHECK (nonAscii == 0);
        }
    }

    // 2. Three-parameter contract in exact storage order, 6 factory presets, 0-sample latency
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrToneShaper);
    REQUIRE (specs.size() == 3u);
    CHECK (specs[0].id == std::string ("tone"));
    CHECK (specs[0].min == Approx (-10.0f));
    CHECK (specs[0].max == Approx (10.0f));
    CHECK (specs[0].defaultValue == Approx (0.0f));
    CHECK (specs[1].id == std::string ("body"));
    CHECK (specs[1].min == Approx (-10.0f));
    CHECK (specs[1].max == Approx (10.0f));
    CHECK (specs[1].defaultValue == Approx (0.0f));
    CHECK (specs[2].id == std::string ("outputDb"));
    CHECK (specs[2].min == Approx (-18.0f));
    CHECK (specs[2].max == Approx (18.0f));
    CHECK (specs[2].defaultValue == Approx (0.0f));

    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::mrToneShaper));
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrToneShaper);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 512);
        CHECK (fx->latencySamples() == 0);
    }

    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrToneShaper);
    REQUIRE (presets.size() == 6u);

    // Formatting contract: Tone & Body unitless, Output in dB
    CHECK (MrToneShaperView::formatParamValue (dsp::mrToneShaper::toneIndex, 0.0) == "0.0");
    CHECK (MrToneShaperView::formatParamValue (dsp::mrToneShaper::toneIndex, 3.2) == "+3.2");
    CHECK (MrToneShaperView::formatParamValue (dsp::mrToneShaper::bodyIndex, -1.5) == "-1.5");
    CHECK_FALSE (MrToneShaperView::formatParamValue (dsp::mrToneShaper::bodyIndex, 4.2).contains ("dB"));
    CHECK (MrToneShaperView::formatParamValue (dsp::mrToneShaper::outputIndex, 0.0) == "0.0 dB");
    CHECK (MrToneShaperView::formatParamValue (dsp::mrToneShaper::outputIndex, 0.5) == "+0.5 dB");
    CHECK (MrToneShaperView::formatParamValue (dsp::mrToneShaper::outputIndex, -1.0) == "-1.0 dB");

    // 3. Settled native DSP magnitude vs plotted curve across ALL 5 sample rates (44.1, 48, 88.2, 96, 192 kHz)
    struct CurveCase { const char* name; float tone; float body; float outDb; };
    const std::array<CurveCase, 6> curveCases { {
        { "Neutral",            0.0f,   0.0f,  0.0f },
        { "Vocal Presence",     3.2f,  -1.5f,  0.0f },
        { "Warm Vintage Tilt", -2.8f,   2.4f,  0.0f },
        { "Mud Cleanup +0.5",   0.8f,  -4.5f,  0.5f },
        { "Extreme Boost",     10.0f,  10.0f,  6.0f },
        { "Extreme Cut",      -10.0f, -10.0f, -6.0f }
    } };
    const std::array<double, 5> sampleRates { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 };
    const std::array<double, 8> testFreqs { 60.0, 110.0, 185.0, 240.0, 1000.0, 2400.0, 8000.0, 15000.0 };

    std::ostringstream curveReport;
    curveReport << std::fixed << std::setprecision (5);
    double overallMaxErrDb = 0.0;
    int totalCurvePoints = 0;

    for (const double sr : sampleRates)
    {
        double srMaxErr = 0.0;
        for (const auto& cc : curveCases)
        {
            for (const double f : testFreqs)
            {
                const double cycles = std::max (8.0, std::round (f * 0.06));
                const int measSamples = std::max (256, static_cast<int> (std::round (cycles * sr / f)));
                const double exactFreq = cycles * sr / static_cast<double> (measSamples);

                const double measured = measureSettledNativeDb (sr, cc.tone, cc.body, cc.outDb, f);
                const auto plotted = MrToneShaperView::evaluateResponse (exactFreq, sr, cc.tone, cc.body, cc.outDb);

                // Total minus Shape must equal Output dB at every frequency
                CHECK (plotted.totalDb - plotted.shapeDb == Approx (static_cast<double> (cc.outDb)).margin (1.0e-9));

                const double err = std::abs (measured - plotted.totalDb);
                srMaxErr = std::max (srMaxErr, err);
                overallMaxErrDb = std::max (overallMaxErrDb, err);
                ++totalCurvePoints;

                INFO ("sr=" << sr << " case=" << cc.name << " f=" << exactFreq
                      << " measured=" << measured << " plotted=" << plotted.totalDb << " err=" << err);
                CHECK (err < 0.03);
            }
        }
        curveReport << "sr=" << static_cast<int> (sr) << " max_error_db=" << srMaxErr << "\n";
    }
    curveReport << "total_points=" << totalCurvePoints << " overall_max_error_db=" << overallMaxErrDb << "\n";
    CHECK (overallMaxErrDb < 0.03);

    // Neutral exact flat 0.0 dB across frequencies
    for (const double f : testFreqs)
    {
        const auto neu = MrToneShaperView::evaluateResponse (f, 48000.0, 0.0f, 0.0f, 0.0f);
        CHECK (neu.shapeDb == Approx (0.0).margin (1.0e-12));
        CHECK (neu.totalDb == Approx (0.0).margin (1.0e-12));
    }

    // 4. Native MrToneShaperView interaction, geometry, bypass sync, Shape/Total invariance, handles, A/B, drawer, presets
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[1].name = "Vocals";
    const auto fxId = song.addEffect (0, "mrToneShaper"); // Master insert (matches SVG Frame 01 "Master")
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrToneShaperView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (960, 508);

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    // Visual geometry verification: Body left of I/O, I/O left of Tone, Tone left of Output, Plot at top
    CHECK (view.bodyKnobBounds().getCentreX() == Approx (92).margin (2));
    CHECK (view.bodyKnobBounds().getCentreY() == Approx (389).margin (2));
    CHECK (view.toneKnobBounds().getCentreX() == Approx (590).margin (2));
    CHECK (view.toneKnobBounds().getCentreY() == Approx (389).margin (2));
    CHECK (view.bodyKnobBounds().getRight() < view.ioSwitchBounds().getX());
    CHECK (view.ioSwitchBounds().getRight() < view.toneKnobBounds().getX());
    CHECK (view.toneKnobBounds().getRight() < view.outputFaderBounds().getX());
    CHECK (view.plotBounds().getBottom() < view.bodyKnobBounds().getY());

    // Controls - 3 drawer
    CHECK (view.controlsDrawerParamCount() == 3);
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (false);
    CHECK_FALSE (view.isControlsDrawerOpen());

    // Shape <-> Total switching MUST NOT mutate audio params, preset label, or undo state
    const auto paramsBeforeMode = studio.project().findEffect (fxId)->params;
    const auto presetBeforeMode = view.currentPresetLabel();
    CHECK (view.isTotalMode());
    view.setResponseMode (false);
    CHECK_FALSE (view.isTotalMode());
    view.setResponseMode (true);
    CHECK (view.isTotalMode());
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeMode);
    CHECK (view.currentPresetLabel() == presetBeforeMode);

    // Bidirectional I/O <-> Active bypass sync + single undo checkpoint
    CHECK_FALSE (view.isBypassed());
    CHECK (view.isHeaderActiveOn());
    view.toggleSharedBypass();
    CHECK (view.isBypassed());
    CHECK_FALSE (view.isHeaderActiveOn());
    CHECK (studio.project().findEffect (fxId)->bypassed);
    studio.undo();
    CHECK_FALSE (view.isBypassed());
    CHECK (view.isHeaderActiveOn());
    studio.redo();
    CHECK (view.isBypassed());
    CHECK_FALSE (view.isHeaderActiveOn());
    // External host bypass flip syncs back to front panel
    studio.project().findEffect (fxId)->bypassed = false;
    studio.changed();
    CHECK_FALSE (view.isBypassed());
    CHECK (view.isHeaderActiveOn());

    // Direct typed value entry (ID-bound: Tone=0, Body=1, Output=2) + invalid rejection + clamping
    REQUIRE (view.commitValueText (dsp::mrToneShaper::bodyIndex, "-1.5"));
    REQUIRE (view.commitValueText (dsp::mrToneShaper::toneIndex, "+3.2"));
    REQUIRE (view.commitValueText (dsp::mrToneShaper::outputIndex, "+0.5 dB"));
    CHECK_FALSE (view.commitValueText (dsp::mrToneShaper::toneIndex, "not-a-number"));
    CHECK (paramOrDef ("body", 0.0f) == Approx (-1.5f));
    CHECK (paramOrDef ("tone", 0.0f) == Approx (3.2f));
    CHECK (paramOrDef ("outputDb", 0.0f) == Approx (0.5f));

    // UTF-8 minus & clamping
    REQUIRE (view.commitValueText (dsp::mrToneShaper::outputIndex, juce::String::fromUTF8 ("\xE2\x88\x92") + "99 dB"));
    CHECK (paramOrDef ("outputDb", 0.0f) == Approx (-18.0f));
    studio.undo();
    CHECK (paramOrDef ("outputDb", 0.0f) == Approx (0.5f));

    // Fixed-probe vertical handle drags (Body=1, Tone=0) + Escape cancel + Undo/Redo
    view.beginHandleDrag (dsp::mrToneShaper::bodyIndex);
    CHECK (view.isHandleDragging());
    view.updateHandleDrag (4.0f); // -1.5 + 4.0 = +2.5
    CHECK (paramOrDef ("body", 0.0f) == Approx (2.5f));
    CHECK (paramOrDef ("tone", 0.0f) == Approx (3.2f)); // Tone untouched
    view.endHandleDrag (true); // Escape restores -1.5
    CHECK_FALSE (view.isHandleDragging());
    CHECK (paramOrDef ("body", 0.0f) == Approx (-1.5f));

    view.beginHandleDrag (dsp::mrToneShaper::toneIndex);
    view.updateHandleDrag (-5.0f); // 3.2 - 5.0 = -1.8
    view.endHandleDrag (false);
    CHECK (paramOrDef ("tone", 0.0f) == Approx (-1.8f));
    studio.undo();
    CHECK (paramOrDef ("tone", 0.0f) == Approx (3.2f));

    // A/B bank isolation, directional copy (A->B and B->A), and active-bank Restore preserving outer bypass
    view.selectBank (1);
    REQUIRE (view.commitValueText (dsp::mrToneShaper::bodyIndex, "6.0"));
    view.selectBank (0);
    CHECK (paramOrDef ("body", 0.0f) == Approx (-1.5f));
    view.copyActiveBankToOther(); // A -> B
    view.selectBank (1);
    CHECK (paramOrDef ("body", 0.0f) == Approx (-1.5f));
    REQUIRE (view.commitValueText (dsp::mrToneShaper::toneIndex, "-7.0"));
    view.copyActiveBankToOther(); // B -> A
    view.selectBank (0);
    CHECK (paramOrDef ("tone", 0.0f) == Approx (-7.0f));
    studio.project().findEffect (fxId)->bypassed = true;
    studio.changed();
    // Active preset baseline matched "Vocal Presence & Warmth" (3.2, -1.5, 0.0) when those params were entered above;
    // Restore resets ONLY Bank A back to that baseline while preserving outer bypass and Bank B.
    view.restoreActiveBankToPreset();
    CHECK (paramOrDef ("tone", 0.0f) == Approx (3.2f));
    CHECK (paramOrDef ("body", 0.0f) == Approx (-1.5f));
    CHECK (paramOrDef ("outputDb", 0.0f) == Approx (0.0f));
    CHECK (studio.project().findEffect (fxId)->bypassed == true); // outer bypass preserved!
    studio.project().findEffect (fxId)->bypassed = false;
    studio.changed();

    // User preset Save & Delete via real effectPresets service (isolated temp folder)
    {
        const auto tmpLib = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("ms-tone-shaper-presets-" + juce::Uuid().toString().substring (0, 8));
        REQUIRE (tmpLib.createDirectory());
        const auto folder = effectPresets::folderFor (tmpLib, dsp::EffectType::mrToneShaper);

        effectPresets::UserPreset up;
        up.type = dsp::EffectType::mrToneShaper;
        up.name = "My Custom Warm Air Tilt Preset";
        up.params = { { "tone", 2.5f }, { "body", 1.8f }, { "outputDb", -0.5f } };
        REQUIRE (effectPresets::save (folder, up).wasOk());

        const auto listed = effectPresets::listFor (tmpLib, dsp::EffectType::mrToneShaper);
        REQUIRE (listed.size() == 1u);
        CHECK (listed[0].name == up.name);
        CHECK (listed[0].params.at ("tone") == Approx (2.5f));
        CHECK (listed[0].params.at ("body") == Approx (1.8f));
        CHECK (listed[0].params.at ("outputDb") == Approx (-0.5f));

        // Delete user preset file cleanly (factory presets stay immutable in code)
        REQUIRE (listed[0].file.deleteFile());
        CHECK (effectPresets::listFor (tmpLib, dsp::EffectType::mrToneShaper).empty());
        CHECK (dsp::builtInPresets (dsp::EffectType::mrToneShaper).size() == 6u);
        tmpLib.deleteRecursively();
    }

    // Automation poll anti-feedback check (syncAutomationNow never mutates project params)
    {
        const auto beforeAuto = studio.project().findEffect (fxId)->params;
        view.syncAutomationNow();
        CHECK (studio.project().findEffect (fxId)->params == beforeAuto);
    }

    // Cycling all 14 Looks & Zoom 50%..200% must NEVER mutate parameters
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
        CHECK (view.currentScale() == Approx (sc).margin (0.01f));
        const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (snap.isValid());
        CHECK (countNonUniformPixels (snap) > 5000);
    }
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeLooks);
    view.setSize (960, 508);

    // Default scale save/reset persistence
    MrToneShaperView::saveDefaultScale (1.25f);
    CHECK (MrToneShaperView::loadDefaultScale() == Approx (1.25f));
    MrToneShaperView::resetDefaultScale();
    CHECK (MrToneShaperView::loadDefaultScale() == Approx (1.0f));
    MrToneShaperView::saveDefaultScale (savedScaleBefore);

    // 5. Optional QA capture of ALL 6 SVG target states, extra scales/Looks/states, audio parity & CPU
    const auto afterDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRTONESHAPER_AFTER_DIR", "");
    if (afterDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (afterDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Contract verification file
        {
            std::ofstream cf (outDir / "contract_after.txt", std::ios::binary);
            auto fx = dsp::createEffect (dsp::EffectType::mrToneShaper);
            cf << "effect=mrToneShaper\n";
            cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::mrToneShaper) ? 1 : 0) << "\n";
            cf << "latencySamples=" << fx->latencySamples() << "\n";
            cf << "paramCount=" << specs.size() << "\n";
            for (size_t i = 0; i < specs.size(); ++i)
            {
                cf << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
                   << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue << "\n";
            }
            cf << "presets=" << presets.size() << "\n";
            cf << "default|Default|Default|0|0|0\n";
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::mrToneShaper, p);
                cf << p.id << "|" << p.name << "|" << p.group;
                for (float v : vals)
                    cf << "|" << v;
                cf << "\n";
            }
        }

        // Curve accuracy report across all 5 sample rates
        {
            std::ofstream cr (outDir / "curve_accuracy.txt", std::ios::binary);
            cr << curveReport.str();
        }

        // Canonical deterministic audio render + exact bit-identity comparison against before/audio_mrtoneshaper.f32
        const auto afterAudio = buildCanonicalAudioSuite();
        {
            std::ofstream af (outDir / "audio_mrtoneshaper_after.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }
        const auto beforeDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRTONESHAPER_BEFORE_DIR", "");
        if (beforeDirStr.isNotEmpty())
        {
            const std::filesystem::path beforeAudioPath = std::filesystem::path (beforeDirStr.toStdString()) / "audio_mrtoneshaper.f32";
            REQUIRE (std::filesystem::exists (beforeAudioPath));
            std::ifstream bf (beforeAudioPath, std::ios::binary);
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));

            float maxDiff = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDiff = std::max (maxDiff, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDiff == 0.0f);
            CHECK (afterAudio == beforeAudio);
        }

        // CPU measurement (identical methodology to cpu_before.txt)
        resetToDefault (studio, fxId);
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.setSize (960, 508);
        view.sendLookAndFeelChange();

        const double dspClosedMs = measureDspMs (1000);

        const auto idleT0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 60; ++i)
        {
            auto im = view.createComponentSnapshot (view.getLocalBounds(), false);
            juce::ignoreUnused (im);
        }
        const auto idleT1 = std::chrono::steady_clock::now();
        const double openIdleMs = std::chrono::duration<double, std::milli> (idleT1 - idleT0).count();

        const auto actT0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 60; ++i)
        {
            if (auto* e = studio.project().findEffect (fxId))
            {
                e->params["tone"] = -5.0f + static_cast<float> (i) * (10.0f / 59.0f);
                e->params["body"] = 4.0f - static_cast<float> (i) * (8.0f / 59.0f);
                e->params["outputDb"] = -2.0f + static_cast<float> (i) * (4.0f / 59.0f);
            }
            studio.changed();
            auto im = view.createComponentSnapshot (view.getLocalBounds(), false);
            juce::ignoreUnused (im);
        }
        const auto actT1 = std::chrono::steady_clock::now();
        const double openActiveMs = std::chrono::duration<double, std::milli> (actT1 - actT0).count();

        {
            std::ofstream cpuf (outDir / "cpu_after.txt", std::ios::binary);
            cpuf << "dsp_closed_1000x256_ms=" << dspClosedMs << "\n";
            cpuf << "open_idle_60_frames_ms=" << openIdleMs << "\n";
            cpuf << "open_idle_per_frame_ms=" << (openIdleMs / 60.0) << "\n";
            cpuf << "open_active_60_edits_ms=" << openActiveMs << "\n";
            cpuf << "open_active_per_edit_ms=" << (openActiveMs / 60.0) << "\n";
        }

        // === Capture ALL 6 SVG Target States ===
        view.setPreviewSampleRate (48000.0);
        view.setHoverProbeForTest (std::nullopt);

        // Frame 01: Default in Moss & Signal (960x508, Total) on a clean fresh Default instance
        resetToDefault (studio, fxId);
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrToneShaperView freshDefaultView (studio, fxId);
            freshDefaultView.setLookAndFeel (&lnf);
            freshDefaultView.setPreviewSampleRate (48000.0);
            freshDefaultView.setResponseMode (true);
            freshDefaultView.setSize (960, 508);
            freshDefaultView.sendLookAndFeelChange();
            CHECK (freshDefaultView.currentPresetLabel() == "Default");
            savePng (freshDefaultView.createComponentSnapshot (freshDefaultView.getLocalBounds(), false),
                     outDir / "frame01-default-moss-signal.png");
            freshDefaultView.setLookAndFeel (nullptr);
        }

        // Frame 02: Vocal Presence & Warmth in Moss & Signal (960x508, Total)
        applyPresetToEffect (studio, fxId, "mrToneShaperVocalPresence");
        view.setResponseMode (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "frame02-vocal-presence-moss-signal.png");

        // Extra: Hover probe readout at 2.4 kHz on Vocal Presence
        view.setHoverProbeForTest (2400.0);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-hover-probe.png");
        view.setHoverProbeForTest (std::nullopt);

        // Frame 03: Warm Vintage Tilt in Afterglow (960x508, Shape)
        applyPresetToEffect (studio, fxId, "mrToneShaperWarmBus");
        applyLook ("afterglow");
        lnf.applyTokens();
        view.setResponseMode (false);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "frame03-warm-vintage-afterglow-shape.png");

        // Frame 04: Low-Mid Mud Cleanup in Paper Atelier (960x508, Total)
        applyPresetToEffect (studio, fxId, "mrToneShaperMudCleanup");
        applyLook ("paper-atelier");
        lnf.applyTokens();
        view.setResponseMode (true);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "frame04-mud-cleanup-paper-atelier.png");

        // Frame 05: Bass Chest Punch in High Contrast at 50% (480x254, Total)
        applyPresetToEffect (studio, fxId, "mrToneShaperBassWeight");
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.setResponseMode (true);
        view.setSize (480, 254);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "frame05-bass-chest-high-contrast-50pct.png");

        // Frame 06: Bypassed in Moss & Signal at 50% (480x254, Bass Chest Punch stored dashed)
        applyLook ("moss-signal");
        lnf.applyTokens();
        studio.project().findEffect (fxId)->bypassed = true;
        studio.changed();
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "frame06-bypassed-moss-signal-50pct.png");

        // Extra: Bypassed at 100% (960x508)
        view.setSize (960, 508);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-bypassed-100pct.png");
        studio.project().findEffect (fxId)->bypassed = false;
        studio.changed();

        // Extra: Scales 69%, 70%, 125%, 150%, 200% (Vocal Presence in Moss & Signal)
        applyPresetToEffect (studio, fxId, "mrToneShaperVocalPresence");
        for (const auto& [name, sc] : std::array<std::pair<const char*, float>, 5> { {
                 { "extra-69pct-compact.png", 0.69f },
                 { "extra-70pct-full.png",    0.70f },
                 { "extra-125pct.png",        1.25f },
                 { "extra-150pct.png",        1.50f },
                 { "extra-200pct.png",        2.00f }
             } })
        {
            view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
            view.sendLookAndFeelChange();
            savePng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / name);
        }
        view.setSize (960, 508);

        // Extra: Dusk Rose Look
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-look-dusk-rose.png");

        // Extra: External JSON custom ThemeDocument applied live without restart
        {
            auto customDoc = ui::factoryThemeDocuments()[0]; // Studio Night base
            customDoc.id = model::theme::generateUserThemeId();
            customDoc.name = "Cobalt Studio Custom";
            customDoc.colours["accent"]     = 0xFF38D9A9u;
            customDoc.colours["accentSoft"] = 0x3338D9A9u;
            customDoc.colours["band4"]      = 0xFF54C7FFu;
            customDoc.colours["band2"]      = 0xFFE599F7u;
            applyThemeDocument (customDoc);
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                     outDir / "extra-look-external-json-custom.png");
        }

        // Extra: Auto-ranged +/-36 dB extreme response (Tone +10, Body +10, Output +18)
        applyLook ("moss-signal");
        lnf.applyTokens();
        if (auto* e = studio.project().findEffect (fxId))
        {
            e->params["tone"] = 10.0f;
            e->params["body"] = 10.0f;
            e->params["outputDb"] = 18.0f;
        }
        studio.changed();
        view.setResponseMode (true);
        view.sendLookAndFeelChange();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-extreme-36db-range.png");

        // Extra: Keyboard focus ring on Body knob
        applyPresetToEffect (studio, fxId, "mrToneShaperVocalPresence");
        view.focusBodyKnobForTest();
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-keyboard-focus.png");
        view.clearFocusOverrideForTest();

        // Extra: Controls - 3 drawer open
        view.setControlsDrawerOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false),
                 outDir / "extra-controls-drawer.png");
        view.setControlsDrawerOpen (false);

        // Extra: Long user preset name truncation check via real preset save
        {
            const auto folder = effectPresets::folderFor (studio.userLibraryFolder(), dsp::EffectType::mrToneShaper);
            effectPresets::UserPreset longP;
            longP.type = dsp::EffectType::mrToneShaper;
            longP.name = "Ultra Wide Mastering Air & Chest Weight Showcase Preset";
            longP.params = { { "tone", 5.5f }, { "body", 3.5f }, { "outputDb", -1.5f } };
            if (effectPresets::save (folder, longP).wasOk())
            {
                if (auto* e = studio.project().findEffect (fxId))
                {
                    e->params["tone"] = 5.5f;
                    e->params["body"] = 3.5f;
                    e->params["outputDb"] = -1.5f;
                }
                studio.changed();
                // Re-create view so PluginChrome reloads preset list and displays the long user preset name
                MrToneShaperView longView (studio, fxId);
                longView.setLookAndFeel (&lnf);
                longView.setSize (960, 508);
                longView.sendLookAndFeelChange();
                savePng (longView.createComponentSnapshot (longView.getLocalBounds(), false),
                         outDir / "extra-long-preset-name.png");
                longView.setLookAndFeel (nullptr);
                effectPresets::fileFor (folder, longP.name).deleteFile();
            }
        }
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
