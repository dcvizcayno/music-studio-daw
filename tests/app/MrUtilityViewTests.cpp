#include <EffectPresets.h>
#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrUtilityView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrUtility.h>
#include <ms/model/Project.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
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

    // Identical legacy 7-param render suite to baseline capture (must match audio_before.f32 with maxDiff == 0.0f)
    std::vector<float> renderLegacyCase (const std::array<float, 7>& p7, double sr = 48000.0, bool silence = false)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrUtility);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        for (int i = 0; i < 7; ++i)
            fx->setParam (i, p7[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800;
        std::vector<float> l (static_cast<size_t> (total), 0.0f);
        std::vector<float> r (static_cast<size_t> (total), 0.0f);
        if (! silence)
        {
            for (int i = 0; i < total; ++i)
            {
                const double t = static_cast<double> (i) / sr;
                l[static_cast<size_t> (i)] = static_cast<float> (
                    0.26 * std::sin (2.0 * std::numbers::pi * 110.0 * t)
                  + 0.16 * std::sin (2.0 * std::numbers::pi * 554.37 * t)
                  + 0.11 * std::sin (2.0 * std::numbers::pi * 2400.0 * t)
                  + 0.06 * std::sin (2.0 * std::numbers::pi * 7800.0 * t));
                r[static_cast<size_t> (i)] = static_cast<float> (
                    0.24 * std::cos (2.0 * std::numbers::pi * 110.0 * t)
                  + 0.15 * std::sin (2.0 * std::numbers::pi * 659.25 * t)
                  + 0.10 * std::cos (2.0 * std::numbers::pi * 2600.0 * t)
                  + 0.07 * std::cos (2.0 * std::numbers::pi * 8400.0 * t));
            }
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

    std::vector<float> buildCanonicalLegacyAudioSuite()
    {
        std::vector<float> allAudio;
        auto append = [&] (const std::vector<float>& v) { allAudio.insert (allAudio.end(), v.begin(), v.end()); };

        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrUtility);
        REQUIRE (presets.size() == 6u);
        for (double sr : { 48000.0, 44100.0 })
        {
            for (const auto& p : presets)
            {
                const auto vals = dsp::valuesFor (dsp::EffectType::mrUtility, p);
                REQUIRE (vals.size() == 22u);
                std::array<float, 7> a {};
                for (size_t i = 0; i < 7u; ++i)
                    a[i] = vals[i];
                append (renderLegacyCase (a, sr));
            }
        }

        append (renderLegacyCase ({ 6.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, 48000.0));
        append (renderLegacyCase ({ -12.0f, 1.8f, -0.5f, 0.0f, 0.0f, 0.0f, 0.0f }, 48000.0));
        append (renderLegacyCase ({ 3.0f, 0.35f, 0.65f, 1.0f, 0.0f, 0.0f, 1.0f }, 48000.0));
        append (renderLegacyCase ({ 0.0f, 1.5f, -0.3f, 0.0f, 1.0f, 1.0f, 0.0f }, 48000.0));
        append (renderLegacyCase ({ 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, 48000.0, true));
        return allAudio;
    }

    // Generates real stereo test signals through MrUtility DSP to produce authentic post-output AnalyzerSnapshots
    std::unique_ptr<dsp::mrUtility::AnalyzerSnapshot> renderRealSnapshot (int sourceKind, const model::Effect& fxModel, bool runBypassed = false)
    {
        constexpr double sr = 48000.0;
        constexpr int n = 24000;
        std::vector<float> l (static_cast<size_t> (n), 0.0f);
        std::vector<float> r (static_cast<size_t> (n), 0.0f);

        std::uint32_t seed = 4137u;
        auto noise = [&] () -> double
        {
            seed = static_cast<std::uint32_t> ((static_cast<std::uint64_t> (seed) * 16807ull) % 2147483647ull);
            return 2.0 * static_cast<double> (seed) / 2147483647.0 - 1.0;
        };

        std::vector<float> g (static_cast<size_t> (n), 0.0f);
        for (int i = 0; i < n; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            const double u = std::fmod (t, 0.5);
            const double z = std::fmod (t, 0.25);
            const double f = 130.813;
            const double env = std::min (1.0, u * 170.0) * std::min (1.0, (0.5 - u) * 60.0);
            double chord = 0.0;
            constexpr double mults[3] { 1.0, 1.5, 2.5 };
            for (int j = 0; j < 3; ++j)
            {
                const double d = u - 0.018 * static_cast<double> (j);
                if (d > 0.0)
                {
                    const double w = 2.0 * std::numbers::pi * f * mults[j] * d;
                    chord += (std::sin (w) + 0.42 * std::sin (2.0 * w) + 0.23 * std::sin (3.01 * w)
                              + 0.11 * std::sin (7.0 * w) + 0.06 * std::sin (11.0 * w))
                           * 0.11 * std::exp (-6.0 * d) * std::min (1.0, d * 500.0);
                }
            }
            g[static_cast<size_t> (i)] = static_cast<float> (chord * env);

            if (sourceKind == 0) // Stereo session
            {
                const double kick = 0.36 * std::sin (2.0 * std::numbers::pi * (54.0 * u + 1.8 * (1.0 - std::exp (-45.0 * u)))) * std::exp (-20.0 * u);
                const double bass = 0.19 * std::sin (std::numbers::pi * f * u) * std::exp (-2.0 * u) * env;
                const double hat = 0.058 * std::exp (-44.0 * z);
                const double mid = kick + bass + 0.66 * static_cast<double> (g[static_cast<size_t> (i)]);
                const double p = 2.0 * std::numbers::pi * f * u;
                const double gDel = i > 680 ? static_cast<double> (g[static_cast<size_t> (i - 680)]) : 0.0;
                l[static_cast<size_t> (i)] = static_cast<float> (mid + hat * noise() + env * (0.111 * std::sin (p * 2.006) + 0.07 * std::sin (p * 3.0) + 0.038 * std::sin (p * 5.013)) + 0.32 * static_cast<double> (g[static_cast<size_t> (i)]));
                r[static_cast<size_t> (i)] = static_cast<float> (mid + hat * noise() + env * (0.116 * std::sin (p * 1.498) + 0.072 * std::sin (p * 2.52) + 0.036 * std::sin (p * 6.991)) + 0.48 * gDel);
            }
            else if (sourceKind == 1) // Mono guitar
            {
                l[static_cast<size_t> (i)] = g[static_cast<size_t> (i)];
                r[static_cast<size_t> (i)] = g[static_cast<size_t> (i)];
            }
            else // Phase test (opposite polarity)
            {
                l[static_cast<size_t> (i)] = g[static_cast<size_t> (i)];
                r[static_cast<size_t> (i)] = -g[static_cast<size_t> (i)];
            }
        }

        auto fx = dsp::createEffect (dsp::EffectType::mrUtility);
        REQUIRE (fx != nullptr);
        fx->prepare (sr, 256);
        const auto& specs = dsp::mrUtility::specs();
        for (size_t i = 0; i < specs.size(); ++i)
        {
            if (runBypassed)
                fx->setParam (static_cast<int> (i), specs[i].defaultValue);
            else
            {
                const auto it = fxModel.params.find (specs[i].id);
                fx->setParam (static_cast<int> (i), it != fxModel.params.end() ? it->second : specs[i].defaultValue);
            }
        }
        fx->reset();

        for (int pos = 0; pos < n; pos += 256)
            fx->process (l.data() + pos, r.data() + pos, std::min (256, n - pos), nullptr, nullptr, 120.0);

        auto snap = std::make_unique<dsp::mrUtility::AnalyzerSnapshot>();
        REQUIRE (dsp::mrUtility::readAnalyzerSnapshot (*fx, *snap));
        return snap;
    }

    void resetToDefaults (Studio& studio, model::Id fxId)
    {
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        e->params.clear();
        for (const auto& sp : dsp::mrUtility::specs())
            e->params[sp.id] = sp.defaultValue;
        e->bypassed = false;
        studio.changed();
    }

    void applyPresetById (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrUtility);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const dsp::BuiltInPreset& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto& specs = dsp::mrUtility::specs();
        const auto vals = dsp::valuesFor (dsp::EffectType::mrUtility, *it);
        for (size_t i = 0; i < specs.size(); ++i)
            e->params[specs[i].id] = vals[i];
        e->bypassed = false;
        studio.changed();
    }
}

TEST_CASE ("Mr Utility v5.1 contract, clean-room tokens, legacy compatibility, UI interactions, Looks, Help and captures", "[ui][mrUtility]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    const auto savedLookBefore = currentLook().id;
    const float savedScaleBefore = MrUtilityView::loadDefaultScale();
    StudioLookAndFeel lnf;
    applyLook ("moss-signal");
    lnf.applyTokens();

    // 1. Clean-room source audit: zero juce::Colours::, zero hardcoded hex, pure ASCII, LF-only
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/dsp/include/ms/dsp/MrUtility.h",
                                 "src/dsp/src/MrUtility.cpp",
                                 "src/app/views/MrUtilityView.h",
                                 "src/app/views/MrUtilityView.cpp",
                                 "src/app/ui/PluginChrome.h",
                                 "src/app/ui/PluginChrome.cpp",
                                 "resources/guides/mr-utility.json" })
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

    // 2. Legacy 7-param project recall & 6 factory preset contract
    {
        auto orig = model::Project::createDemo();
        const auto fxId = orig.addEffect (0, "mrUtility");
        REQUIRE (fxId != model::invalidId);
        auto* e = orig.findEffect (fxId);
        REQUIRE (e != nullptr);
        // Simulate an old 7-parameter session with only the original 7 keys present
        e->params.clear();
        e->params["gainDb"]  = -4.5f;
        e->params["width"]   = 1.25f;
        e->params["balance"] = -0.35f;
        e->params["invertL"] = 1.0f;
        e->params["invertR"] = 0.0f;
        e->params["mono"]    = 0.0f;
        e->params["swapLR"]  = 1.0f;

        const auto json = projectToJson (orig);
        model::Project loaded;
        REQUIRE (projectFromJson (json, loaded).ok());
        const model::Effect* le = nullptr;
        for (const auto& ch : loaded.mixer)
            for (const auto& fxItem : ch.effects)
                if (fxItem.type == "mrUtility")
                    le = &fxItem;
        REQUIRE (le != nullptr);
        CHECK (le->params.at ("gainDb")  == Approx (-4.5f));
        CHECK (le->params.at ("width")   == Approx (1.25f));
        CHECK (le->params.at ("balance") == Approx (-0.35f));
        CHECK (le->params.at ("invertL") == Approx (1.0f));
        CHECK (le->params.at ("swapLR")  == Approx (1.0f));
        // Missing new keys default cleanly to neutral when resolved
        auto fx = dsp::createEffect (dsp::EffectType::mrUtility);
        REQUIRE (fx != nullptr);
        const auto& specs = dsp::mrUtility::specs();
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const auto it = le->params.find (specs[i].id);
            fx->setParam (static_cast<int> (i), it != le->params.end() ? it->second : specs[i].defaultValue);
        }
        CHECK (fx->param (dsp::mrUtility::stereoizeIndex) == Approx (0.0f));
        CHECK (fx->param (dsp::mrUtility::bandModeIndex) == Approx (1.0f));
        for (int b = 0; b < 4; ++b)
        {
            CHECK (fx->param (dsp::mrUtility::band1WidthIndex + b) == Approx (1.0f));
            CHECK (fx->param (dsp::mrUtility::band1OnIndex + b) == Approx (1.0f));
        }

        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrUtility);
        REQUIRE (presets.size() == 6u);
        CHECK (presets[0].id == "mrUtilityNeutral");
        CHECK (presets[1].id == "mrUtilityTrimMinus6");
        CHECK (presets[2].id == "mrUtilityMonoCheck");
        CHECK (presets[3].id == "mrUtilityWide135");
        CHECK (presets[4].id == "mrUtilityTightFocus");
        CHECK (presets[5].id == "mrUtilityFlipLeft");
    }

    // 3. Piecewise-log band geometry keeps >= 40 logical px per band even at extreme crossover splits
    {
        for (float s1 : { 60.0f, 120.0f, 200.0f })
            for (float s2 : { 400.0f, 650.0f, 1200.0f })
                for (float s3 : { 2500.0f, 3600.0f, 7000.0f })
                {
                    const auto edges = MrUtilityView::computeBandEdges (s1, s2, s3);
                    CHECK (edges[0] == Approx (320.0f));
                    CHECK (edges[4] == Approx (118.0f));
                    for (int b = 0; b < 4; ++b)
                        CHECK ((edges[static_cast<size_t> (b)] - edges[static_cast<size_t> (b + 1)]) >= 39.99f);
                }
    }

    // 4. Native 960x588 MrUtilityView interactions, Hold, Band Width, Reset bands, A/B, Undo/Redo, Help & Looks
    Studio studio;
    const auto fxId = studio.project().addEffect (0, "mrUtility");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrUtilityView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (MrUtilityView::baseWidth, MrUtilityView::baseHeight);

    CHECK (MrUtilityView::baseWidth == 960);
    CHECK (MrUtilityView::baseHeight == 588);
    CHECK (view.controlsDrawerParamCount() == 22);

    auto paramOrDef = [&] (const char* id, float def) -> float
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = e->params.find (id);
        return it != e->params.end() ? it->second : def;
    };

    // Scope mode switching & Hold never mutate DSP parameters, preset label, or undo stack
    {
        const auto beforeP = studio.project().findEffect (fxId)->params;
        const auto beforeLbl = view.currentPresetLabel();
        const bool beforeUndo = studio.canUndo();
        for (int m : { 0, 2, 1 })
        {
            view.setScopeMode (m);
            CHECK (view.scopeMode() == m);
        }
        view.setHold (true);
        CHECK (view.isHeld());
        view.setHold (false);
        CHECK_FALSE (view.isHeld());
        CHECK (studio.project().findEffect (fxId)->params == beforeP);
        CHECK (view.currentPresetLabel() == beforeLbl);
        CHECK (studio.canUndo() == beforeUndo);
    }

    // Band handle drag on disabled band enables BOTH that band AND master bandMode in ONE undo step
    {
        view.toggleParam (dsp::mrUtility::bandModeIndex); // off
        view.toggleParam (dsp::mrUtility::band1OnIndex);  // off
        CHECK (paramOrDef ("bandMode", 1.0f) == Approx (0.0f));
        CHECK (paramOrDef ("band1On", 1.0f) == Approx (0.0f));

        view.setBandWidthFromHandle (0, 0.25f, true);
        CHECK (paramOrDef ("bandMode", 0.0f) == Approx (1.0f));
        CHECK (paramOrDef ("band1On", 0.0f) == Approx (1.0f));
        CHECK (paramOrDef ("band1Width", 1.0f) == Approx (0.25f));

        studio.undo();
        CHECK (paramOrDef ("bandMode", 1.0f) == Approx (0.0f));
        CHECK (paramOrDef ("band1On", 1.0f) == Approx (0.0f));
        CHECK (paramOrDef ("band1Width", 1.0f) == Approx (1.0f));
    }

    // Reset bands restores ONLY indices 10..21 in ONE undo step, preserving Master/Stereoize/Phase
    {
        resetToDefaults (studio, fxId);
        REQUIRE (view.commitValueText (dsp::mrUtility::gainDbIndex, "-6.0 dB"));
        REQUIRE (view.commitValueText (dsp::mrUtility::stereoizeIndex, "on"));
        REQUIRE (view.commitValueText (dsp::mrUtility::band1WidthIndex, "0%"));
        REQUIRE (view.commitValueText (dsp::mrUtility::band4WidthIndex, "165%"));
        REQUIRE (view.commitValueText (dsp::mrUtility::split1Index, "180 Hz"));
        REQUIRE (view.commitValueText (dsp::mrUtility::split3Index, "4.8k"));
        CHECK (paramOrDef ("split3", 3600.0f) == Approx (4800.0f));

        view.resetBandsToDefault();
        CHECK (paramOrDef ("gainDb", 0.0f) == Approx (-6.0f));      // Master preserved!
        CHECK (paramOrDef ("stereoize", 0.0f) == Approx (1.0f));    // Stereoize preserved!
        CHECK (paramOrDef ("band1Width", 0.0f) == Approx (1.0f));
        CHECK (paramOrDef ("band4Width", 0.0f) == Approx (1.0f));
        CHECK (paramOrDef ("split1", 0.0f) == Approx (120.0f));
        CHECK (paramOrDef ("split3", 0.0f) == Approx (3600.0f));

        studio.undo();
        CHECK (paramOrDef ("band1Width", 1.0f) == Approx (0.0f));
        CHECK (paramOrDef ("band4Width", 1.0f) == Approx (1.65f));
        CHECK (paramOrDef ("split1", 120.0f) == Approx (180.0f));
        CHECK (paramOrDef ("split3", 3600.0f) == Approx (4800.0f));
    }

    // Exact numeric entry across all parameter families + invalid input rejection
    {
        resetToDefaults (studio, fxId);
        REQUIRE (view.commitValueText (dsp::mrUtility::gainDbIndex, "+3.5 dB"));
        CHECK (paramOrDef ("gainDb", 0.0f) == Approx (3.5f));
        REQUIRE (view.commitValueText (dsp::mrUtility::balanceIndex, "L 45%"));
        CHECK (paramOrDef ("balance", 0.0f) == Approx (-0.45f));
        REQUIRE (view.commitValueText (dsp::mrUtility::balanceIndex, "R 20%"));
        CHECK (paramOrDef ("balance", 0.0f) == Approx (0.20f));
        REQUIRE (view.commitValueText (dsp::mrUtility::balanceIndex, "-30"));
        CHECK (paramOrDef ("balance", 0.0f) == Approx (-0.30f));
        REQUIRE (view.commitValueText (dsp::mrUtility::balanceIndex, "C"));
        CHECK (paramOrDef ("balance", 0.0f) == Approx (0.0f));
        REQUIRE (view.commitValueText (dsp::mrUtility::delayMsIndex, "18.5 ms"));
        CHECK (paramOrDef ("delayMs", 12.0f) == Approx (18.5f));
        REQUIRE (view.commitValueText (dsp::mrUtility::amountIndex, "64%"));
        CHECK (paramOrDef ("amount", 0.3f) == Approx (0.64f));
        CHECK_FALSE (view.commitValueText (dsp::mrUtility::gainDbIndex, "not-a-number"));
        CHECK_FALSE (view.commitValueText (dsp::mrUtility::split2Index, "bogus"));
    }

    // A/B bank isolation, directional copy BOTH ways, Restore preserving outer bypass, Controls - 22, Help overlay
    {
        resetToDefaults (studio, fxId);
        REQUIRE (view.commitValueText (dsp::mrUtility::widthIndex, "140%"));
        view.selectBank (1);
        REQUIRE (view.commitValueText (dsp::mrUtility::widthIndex, "60%"));
        view.selectBank (0);
        CHECK (paramOrDef ("width", 1.0f) == Approx (1.40f));
        view.copyActiveBankToOther(); // A -> B
        view.selectBank (1);
        CHECK (paramOrDef ("width", 1.0f) == Approx (1.40f));
        REQUIRE (view.commitValueText (dsp::mrUtility::gainDbIndex, "-2.5"));
        view.copyActiveBankToOther(); // B -> A
        view.selectBank (0);
        CHECK (paramOrDef ("gainDb", 0.0f) == Approx (-2.5f));

        studio.project().findEffect (fxId)->bypassed = true;
        studio.changed();
        view.restoreActiveBankToPreset();
        CHECK (studio.project().findEffect (fxId)->bypassed == true);
        studio.project().findEffect (fxId)->bypassed = false;
        studio.changed();

        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        view.setControlsDrawerOpen (false);
        CHECK_FALSE (view.isControlsDrawerOpen());

        // In-editor non-modal Help overlay (backed by mr-utility.json; never native DialogWindow)
        REQUIRE (guides::find ("mr-utility") != nullptr);
        view.setHelpOpen (true);
        CHECK (view.isHelpOpen());
        const auto helpSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (helpSnap.isValid());
        CHECK (countNonUniformPixels (helpSnap) > 10000);
        view.setHelpOpen (false);
        CHECK_FALSE (view.isHelpOpen());
    }

    // Reduced motion, visibility timer teardown & automation anti-feedback
    {
        view.setVisible (true);
        CHECK (view.isEditorTimerRunning());
        view.setReducedMotion (true);
        CHECK (view.isEditorTimerRunning());
        view.setReducedMotion (false);
        view.setVisible (false);
        CHECK_FALSE (view.isEditorTimerRunning());
        view.setVisible (true);
        CHECK (view.isEditorTimerRunning());

        const auto beforeAuto = studio.project().findEffect (fxId)->params;
        view.syncAutomationNow();
        CHECK (studio.project().findEffect (fxId)->params == beforeAuto);
    }

    // All 14 factory Looks + custom JSON ThemeDocument + 50/100/150/200% scaling without mutating params
    {
        resetToDefaults (studio, fxId);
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

        auto customDoc = ui::factoryThemeDocuments()[0];
        customDoc.id = model::theme::generateUserThemeId();
        customDoc.name = "Utility Emerald Custom";
        customDoc.colours["accent"]     = 0xFF2ED573u;
        customDoc.colours["accentSoft"] = 0x332ED573u;
        applyThemeDocument (customDoc);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        const auto customSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        REQUIRE (customSnap.isValid());
        CHECK (countNonUniformPixels (customSnap) > 10000);

        applyLook ("moss-signal");
        lnf.applyTokens();
        for (const float sc : { 0.5f, 1.0f, 1.5f, 2.0f })
        {
            view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (588.0f * sc));
            CHECK (view.currentScale() == Approx (sc).margin (0.01f));
            CHECK (view.vectorscopeCardBounds().getRight() < view.bandWidthCardBounds().getX());
            CHECK (view.vectorscopeCardBounds().getBottom() < view.masterCardBounds().getY());
            CHECK (view.masterCardBounds().getRight() < view.stereoizeCardBounds().getX());
            CHECK (view.stereoizeCardBounds().getRight() < view.phaseCardBounds().getX());
            CHECK (view.masterCardBounds().getBottom() < view.helpButtonBounds().getY());
            const auto scSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (scSnap.isValid());
            CHECK (countNonUniformPixels (scSnap) > 5000);
        }
        CHECK (studio.project().findEffect (fxId)->params == paramsBeforeLooks);
        view.setSize (960, 588);
    }

    // Default scale save/reset persistence
    MrUtilityView::saveDefaultScale (1.25f);
    CHECK (MrUtilityView::loadDefaultScale() == Approx (1.25f));
    MrUtilityView::resetDefaultScale();
    CHECK (MrUtilityView::loadDefaultScale() == Approx (1.0f));
    MrUtilityView::saveDefaultScale (savedScaleBefore);

    // 5. Optional QA captures, baseline bit-exact parity check & CPU metrics (gated by MS_UTILITY_CAPTURE_DIR)
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_UTILITY_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path rootDir (capDirStr.toStdString());
        const std::filesystem::path baseDir = rootDir / "baseline";
        const std::filesystem::path afterDir = rootDir / "after";
        std::filesystem::create_directories (afterDir);

        // 5a. Bit-exact legacy audio parity (maxDiff == 0.0f) against baseline/audio_before.f32
        const auto afterAudio = buildCanonicalLegacyAudioSuite();
        {
            std::ofstream af (afterDir / "audio_after.f32", std::ios::binary);
            REQUIRE (af.good());
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }

        float legacyMaxDiff = 0.0f;
        const auto beforeAudioPath = baseDir / "audio_before.f32";
        if (std::filesystem::exists (beforeAudioPath))
        {
            std::ifstream bf (beforeAudioPath, std::ios::binary);
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            for (size_t i = 0; i < afterAudio.size(); ++i)
                legacyMaxDiff = std::max (legacyMaxDiff, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (legacyMaxDiff == 0.0f);
            CHECK (afterAudio == beforeAudio);
        }

        // 5b. Load baseline/legacy_project.mssong and confirm exact 7-param restore + neutral extensions
        const auto legacyProjPath = baseDir / "legacy_project.mssong";
        if (std::filesystem::exists (legacyProjPath))
        {
            const auto raw = readWholeFile (legacyProjPath);
            model::Project loaded;
            REQUIRE (projectFromJson (juce::String::fromUTF8 (raw.c_str()), loaded).ok());
            bool foundUtil = false;
            for (const auto& ch : loaded.mixer)
                for (const auto& fx : ch.effects)
                    if (fx.type == "mrUtility")
                    {
                        foundUtil = true;
                        CHECK (fx.params.at ("gainDb")  == Approx (-3.5f));
                        CHECK (fx.params.at ("width")   == Approx (1.25f));
                        CHECK (fx.params.at ("balance") == Approx (-0.20f));
                        CHECK (fx.params.at ("invertL") == Approx (1.0f));
                        CHECK (fx.params.at ("swapLR")  == Approx (1.0f));
                        CHECK (fx.params.find ("stereoize") == fx.params.end());
                    }
            REQUIRE (foundUtil);
        }

        // 5c. DSP & UI CPU measurements
        double dspNeutralMs = 0.0, dspLegacyActiveMs = 0.0, dspFullV51Ms = 0.0;
        {
            constexpr int total = 480000;
            std::vector<float> l (static_cast<size_t> (total), 0.25f);
            std::vector<float> r (static_cast<size_t> (total), -0.15f);
            auto fx = dsp::createEffect (dsp::EffectType::mrUtility);
            fx->prepare (48000.0, 256);

            auto t0 = std::chrono::steady_clock::now();
            for (int pos = 0; pos < total; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, std::min (256, total - pos), nullptr, nullptr, 120.0);
            auto t1 = std::chrono::steady_clock::now();
            dspNeutralMs = std::chrono::duration<double, std::milli> (t1 - t0).count();

            fx->setParam (dsp::mrUtility::gainDbIndex, -3.0f);
            fx->setParam (dsp::mrUtility::widthIndex, 1.35f);
            fx->setParam (dsp::mrUtility::balanceIndex, 0.2f);
            auto t2 = std::chrono::steady_clock::now();
            for (int pos = 0; pos < total; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, std::min (256, total - pos), nullptr, nullptr, 120.0);
            auto t3 = std::chrono::steady_clock::now();
            dspLegacyActiveMs = std::chrono::duration<double, std::milli> (t3 - t2).count();

            fx->setParam (dsp::mrUtility::stereoizeIndex, 1.0f);
            fx->setParam (dsp::mrUtility::amountIndex, 0.48f);
            fx->setParam (dsp::mrUtility::delayMsIndex, 14.0f);
            fx->setParam (dsp::mrUtility::band1WidthIndex, 0.0f);
            fx->setParam (dsp::mrUtility::band2WidthIndex, 0.78f);
            fx->setParam (dsp::mrUtility::band3WidthIndex, 1.25f);
            fx->setParam (dsp::mrUtility::band4WidthIndex, 1.55f);
            auto t4 = std::chrono::steady_clock::now();
            for (int pos = 0; pos < total; pos += 256)
                fx->process (l.data() + pos, r.data() + pos, std::min (256, total - pos), nullptr, nullptr, 120.0);
            auto t5 = std::chrono::steady_clock::now();
            dspFullV51Ms = std::chrono::duration<double, std::milli> (t5 - t4).count();
        }

        applyPresetById (studio, fxId, "mrUtilityNeutral");
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.setSize (960, 588);
        view.setScopeMode (1);
        view.setPreviewSnapshotForTest (*renderRealSnapshot (0, *studio.project().findEffect (fxId)));
        view.sendLookAndFeelChange();

        auto p0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            auto im = view.createComponentSnapshot (view.getLocalBounds(), false);
            juce::ignoreUnused (im);
        }
        auto p1 = std::chrono::steady_clock::now();
        const double paint100Ms = std::chrono::duration<double, std::milli> (p1 - p0).count();

        {
            std::ofstream mf (afterDir / "after_metrics.txt", std::ios::binary);
            mf << std::fixed << std::setprecision (4);
            mf << "audio_samples=" << afterAudio.size() << "\n";
            mf << "legacy_max_diff=" << legacyMaxDiff << "\n";
            mf << "dsp_10s_neutral_ms=" << dspNeutralMs << "\n";
            mf << "dsp_10s_legacy_active_ms=" << dspLegacyActiveMs << "\n";
            mf << "dsp_10s_full_v51_ms=" << dspFullV51Ms << "\n";
            mf << "paint_100_frames_ms=" << paint100Ms << "\n";
            mf << "paint_per_frame_ms=" << (paint100Ms / 100.0) << "\n";
        }

        // === Capture ALL 6 SVG Acceptance States (960x588) ===
        // Frame 01: 01 Unity Neutral / Polar Level (Moss & Signal, Bank A)
        applyPresetById (studio, fxId, "mrUtilityNeutral");
        applyLook ("moss-signal");
        lnf.applyTokens();
        {
            MrUtilityView f1 (studio, fxId);
            f1.setLookAndFeel (&lnf);
            f1.setSize (960, 588);
            f1.setScopeMode (1);
            f1.setPreviewSnapshotForTest (*renderRealSnapshot (0, *studio.project().findEffect (fxId)));
            f1.sendLookAndFeelChange();
            savePng (f1.createComponentSnapshot (f1.getLocalBounds(), false), afterDir / "native_frame_01.png");
            f1.setLookAndFeel (nullptr);
        }

        // Frame 02: 02 Wide above 120 Hz / Polar Sample (Studio Night, Bank B)
        resetToDefaults (studio, fxId);
        {
            auto* e = studio.project().findEffect (fxId);
            e->params["band1Width"] = 0.0f;
            e->params["band2Width"] = 0.78f;
            e->params["band3Width"] = 1.25f;
            e->params["band4Width"] = 1.55f;
            studio.changed();
        }
        applyLook ("studio-night");
        lnf.applyTokens();
        {
            MrUtilityView f2 (studio, fxId);
            f2.setLookAndFeel (&lnf);
            f2.setSize (960, 588);
            f2.selectBank (1);
            f2.setScopeMode (0);
            f2.setPreviewSnapshotForTest (*renderRealSnapshot (0, *studio.project().findEffect (fxId)));
            f2.sendLookAndFeelChange();
            savePng (f2.createComponentSnapshot (f2.getLocalBounds(), false), afterDir / "native_frame_02.png");
            f2.setLookAndFeel (nullptr);
        }

        // Frame 03: 03 Stereoize on mono guitar / Lissajous (Dusk Rose, Bank B)
        resetToDefaults (studio, fxId);
        {
            auto* e = studio.project().findEffect (fxId);
            e->params["stereoize"] = 1.0f;
            e->params["amount"] = 0.48f;
            e->params["delayMs"] = 14.0f;
            e->params["band1Width"] = 0.0f;
            e->params["band2Width"] = 0.75f;
            studio.changed();
        }
        applyLook ("dusk-rose");
        lnf.applyTokens();
        {
            MrUtilityView f3 (studio, fxId);
            f3.setLookAndFeel (&lnf);
            f3.setSize (960, 588);
            f3.selectBank (1);
            f3.setScopeMode (2);
            f3.setPreviewSnapshotForTest (*renderRealSnapshot (1, *studio.project().findEffect (fxId)));
            f3.sendLookAndFeelChange();
            savePng (f3.createComponentSnapshot (f3.getLocalBounds(), false), afterDir / "native_frame_03.png");
            f3.setLookAndFeel (nullptr);
        }

        // Frame 04: 04 Mono collapse / Porcelain (Porcelain, Bank B)
        applyPresetById (studio, fxId, "mrUtilityMonoCheck");
        applyLook ("porcelain");
        lnf.applyTokens();
        {
            MrUtilityView f4 (studio, fxId);
            f4.setLookAndFeel (&lnf);
            f4.setSize (960, 588);
            f4.selectBank (1);
            f4.setScopeMode (1);
            f4.setPreviewSnapshotForTest (*renderRealSnapshot (0, *studio.project().findEffect (fxId)));
            f4.sendLookAndFeelChange();
            savePng (f4.createComponentSnapshot (f4.getLocalBounds(), false), afterDir / "native_frame_04.png");
            f4.setLookAndFeel (nullptr);
        }

        // Frame 05: 05 Phase test / High Contrast (High Contrast, Bank A, Lissajous, -1.00 Check phase)
        applyPresetById (studio, fxId, "mrUtilityNeutral");
        applyLook ("high-contrast");
        lnf.applyTokens();
        {
            MrUtilityView f5 (studio, fxId);
            f5.setLookAndFeel (&lnf);
            f5.setSize (960, 588);
            f5.setScopeMode (2);
            f5.setPreviewSnapshotForTest (*renderRealSnapshot (2, *studio.project().findEffect (fxId)));
            f5.sendLookAndFeelChange();
            savePng (f5.createComponentSnapshot (f5.getLocalBounds(), false), afterDir / "native_frame_05.png");
            f5.setLookAndFeel (nullptr);
        }

        // Frame 06: 06 Bypass / Linen Soft (Linen Soft, Bank A, Wide Stereo 135%, Bypassed, Polar Level)
        applyPresetById (studio, fxId, "mrUtilityWide135");
        studio.project().findEffect (fxId)->bypassed = true;
        studio.changed();
        applyLook ("linen-soft");
        lnf.applyTokens();
        {
            MrUtilityView f6 (studio, fxId);
            f6.setLookAndFeel (&lnf);
            f6.setSize (960, 588);
            f6.setScopeMode (1);
            f6.setPreviewSnapshotForTest (*renderRealSnapshot (0, *studio.project().findEffect (fxId), true));
            f6.sendLookAndFeelChange();
            savePng (f6.createComponentSnapshot (f6.getLocalBounds(), false), afterDir / "native_frame_06.png");
            f6.setLookAndFeel (nullptr);
        }

        // Extras: 50% zoom, 150% zoom, Controls - 22 drawer, Help overlay, Close splits
        applyPresetById (studio, fxId, "mrUtilityNeutral");
        applyLook ("moss-signal");
        lnf.applyTokens();
        view.setScopeMode (1);
        view.setPreviewSnapshotForTest (*renderRealSnapshot (0, *studio.project().findEffect (fxId)));

        view.setSize (480, 294);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), afterDir / "extra_50pct.png");

        view.setSize (1440, 882);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), afterDir / "extra_150pct.png");

        view.setSize (960, 588);
        view.setControlsDrawerOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), afterDir / "extra_controls_22.png");
        view.setControlsDrawerOpen (false);

        view.setHelpOpen (true);
        savePng (view.createComponentSnapshot (view.getLocalBounds(), false), afterDir / "extra_help_overlay.png");
        view.setHelpOpen (false);

        // Closest allowed crossover splits (200 / 400 / 2500 Hz)
        {
            auto* e = studio.project().findEffect (fxId);
            e->params["split1"] = 200.0f;
            e->params["split2"] = 400.0f;
            e->params["split3"] = 2500.0f;
            e->params["band1Width"] = 0.0f;
            e->params["band2Width"] = 0.78f;
            e->params["band3Width"] = 1.25f;
            e->params["band4Width"] = 1.55f;
            studio.changed();
            view.setPreviewSnapshotForTest (*renderRealSnapshot (0, *e));
            savePng (view.createComponentSnapshot (view.getLocalBounds(), false), afterDir / "extra_close_splits.png");
        }
    }

    view.setLookAndFeel (nullptr);
    applyLook (savedLookBefore);
}
