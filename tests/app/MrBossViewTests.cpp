#include <GuideLibrary.h>
#include <ProjectFile.h>
#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <views/MrBossView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrBoss.h>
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
#include <numbers>
#include <sstream>
#include <string>
#include <vector>

using Catch::Approx;
using namespace ms;
using namespace ms::app;
using namespace ms::ui;
namespace mb = ms::dsp::mrBoss;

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

    float paramVal (Studio& studio, model::Id fxId, const char* id)
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        if (const auto it = e->params.find (id); it != e->params.end())
            return it->second;
        for (const auto& sp : dsp::paramSpecs (dsp::EffectType::mrBoss))
            if (std::string_view (sp.id) == id)
                return sp.defaultValue;
        FAIL ("Unknown Mr Boss parameter id");
        return 0.0f;
    }

    void applyPresetToEffect (Studio& studio, model::Id fxId, const std::string& presetId)
    {
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrBoss);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrBoss);
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        const auto it = std::find_if (presets.begin(), presets.end(),
                                      [&] (const auto& p) { return p.id == presetId; });
        REQUIRE (it != presets.end());
        const auto vals = dsp::valuesFor (dsp::EffectType::mrBoss, *it);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        e->bypassed = false;
        studio.changed();
    }

    std::vector<float> renderMrBossParitySuite (double sr = 48000.0)
    {
        auto renderCase = [sr] (const std::vector<std::pair<int, float>>& overrides, bool silenceInput, bool toggleBypassMid)
        {
            auto fx = dsp::createEffect (dsp::EffectType::mrBoss);
            REQUIRE (fx != nullptr);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrBoss);
            for (size_t i = 0; i < specs.size(); ++i)
                fx->setParam (static_cast<int> (i), specs[i].defaultValue);
            for (const auto& [idx, val] : overrides)
                fx->setParam (idx, val);
            fx->prepare (sr, 256);
            fx->reset();

            constexpr int frames = 9600;
            std::vector<float> l (frames, 0.0f), r (frames, 0.0f);
            if (! silenceInput)
            {
                for (int i = 0; i < frames; ++i)
                {
                    const double t = static_cast<double> (i) / sr;
                    const float env = (i < 7680) ? (0.42f + 0.22f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 2.5 * t))) : 0.0f;
                    l[static_cast<size_t> (i)] = env * (0.45f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t))
                                                      + 0.30f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1100.0 * t + 0.7))
                                                      + 0.22f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 3300.0 * t + 1.9)));
                    r[static_cast<size_t> (i)] = env * (0.38f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 180.0 * t + 0.35))
                                                      + 0.32f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 880.0 * t))
                                                      + 0.24f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 2600.0 * t)));
                }
            }
            for (int pos = 0; pos < frames; pos += 256)
            {
                if (toggleBypassMid && pos == 3072)
                    fx->setParam (mb::activeIndex, 0.0f);
                if (toggleBypassMid && pos == 5632)
                    fx->setParam (mb::activeIndex, 1.0f);
                const int n = std::min (256, frames - pos);
                fx->process (l.data() + pos, r.data() + pos, n, nullptr, nullptr, 120.0);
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

        // 1. Default (Silky, 30% drive, 100% mix, 0 dB, 4x, Active)
        append (renderCase ({}, false, false));

        // 2. All 18 factory presets
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrBoss);
        const auto& presets = dsp::builtInPresets (dsp::EffectType::mrBoss);
        REQUIRE (presets.size() == 18u);
        for (const auto& preset : presets)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrBoss, preset);
            std::vector<std::pair<int, float>> ov;
            for (size_t i = 0; i < vals.size() && i < specs.size(); ++i)
                ov.emplace_back (static_cast<int> (i), vals[i]);
            append (renderCase (ov, false, false));
        }

        // 3. 1x direct mode + custom Dusty mockup state + bypass transition + silence
        append (renderCase ({ { mb::typeIndex, 5.0f }, { mb::driveIndex, 0.51f },
                              { mb::mixIndex, 1.0f }, { mb::outDbIndex, -5.2f },
                              { mb::oversample4xIndex, 1.0f }, { mb::activeIndex, 1.0f } }, false, false));
        append (renderCase ({ { mb::typeIndex, 0.0f }, { mb::driveIndex, 0.85f },
                              { mb::mixIndex, 0.5f }, { mb::oversample4xIndex, 0.0f } }, false, false));
        append (renderCase ({ { mb::typeIndex, 2.0f }, { mb::driveIndex, 0.7f } }, false, true));
        append (renderCase ({}, true, false));
        return all;
    }

    /** Generates a realistic broadband musical chord signal and runs it through the REAL MrBoss DSP
        processor so QA comparison screenshots display genuine IN/OUT peaks and genuine output FFT spectrum. */
    void feedGenuineProcessedAudio (MrBossView& view, Studio& studio, model::Id fxId)
    {
        const auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        auto fx = dsp::createEffect (dsp::EffectType::mrBoss);
        REQUIRE (fx != nullptr);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrBoss);
        for (size_t i = 0; i < specs.size(); ++i)
        {
            const auto it = e->params.find (specs[i].id);
            fx->setParam (static_cast<int> (i), it != e->params.end() ? it->second : specs[i].defaultValue);
        }
        constexpr double sr = 48000.0;
        fx->prepare (sr, 512);
        fx->reset();

        constexpr int total = 8192;
        std::vector<float> inL (total, 0.0f), inR (total, 0.0f);
        const std::array<double, 8> chordHz { 146.83, 220.0, 261.63, 329.63, 440.0, 659.25, 987.77, 1760.0 };
        float pk = 0.0f;
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / sr;
            double sL = 0.0, sR = 0.0;
            for (size_t k = 0; k < chordHz.size(); ++k)
            {
                const double amp = 1.0 / (1.0 + 0.45 * static_cast<double> (k));
                const double w = 2.0 * std::numbers::pi * chordHz[k] * t;
                sL += amp * std::sin (w + 0.25 * static_cast<double> (k));
                sR += amp * std::sin (w + 0.45 * static_cast<double> (k) + 0.2);
            }
            inL[static_cast<size_t> (i)] = static_cast<float> (sL);
            inR[static_cast<size_t> (i)] = static_cast<float> (sR);
            pk = std::max ({ pk, std::fabs (inL[static_cast<size_t> (i)]), std::fabs (inR[static_cast<size_t> (i)]) });
        }
        const float targetScale = 0.616f / std::max (1.0e-5f, pk); // ~-4.2 dBFS peak
        for (int i = 0; i < total; ++i)
        {
            inL[static_cast<size_t> (i)] *= targetScale;
            inR[static_cast<size_t> (i)] *= targetScale;
        }

        auto outL = inL;
        auto outR = inR;
        for (int pos = 0; pos < total; pos += 512)
        {
            const int n = std::min (512, total - pos);
            fx->process (outL.data() + pos, outR.data() + pos, n, nullptr, nullptr, 120.0);
        }

        view.pushInsertSamples (inL.data() + 2048, inR.data() + 2048,
                                outL.data() + 2048, outR.data() + 2048,
                                total - 2048, sr);
    }
}

TEST_CASE ("Mr Boss v5.1 parameter contract, 18 presets, DSP display math and formatting", "[ui][mrBoss]")
{
    // 1. Exact 6-parameter contract
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrBoss);
    REQUIRE (specs.size() == 6u);
    const std::array<const char*, 6> ids { "type", "drive", "mix", "out_db", "oversample_4x", "active" };
    const std::array<float, 6> mins { 0.0f, 0.0f, 0.0f, -15.0f, 0.0f, 0.0f };
    const std::array<float, 6> maxs { 5.0f, 1.0f, 1.0f, 15.0f, 1.0f, 1.0f };
    const std::array<float, 6> defs { 3.0f, 0.30f, 1.0f, 0.0f, 1.0f, 1.0f };
    for (size_t i = 0; i < 6u; ++i)
    {
        CHECK (std::string (specs[i].id) == ids[i]);
        CHECK (specs[i].min == Approx (mins[i]));
        CHECK (specs[i].max == Approx (maxs[i]));
        CHECK (specs[i].defaultValue == Approx (defs[i]));
    }
    CHECK (specs[mb::oversample4xIndex].toggle);
    CHECK (specs[mb::activeIndex].toggle);

    // 2. All 18 factory presets preserved in exact order; Init recalls Silky at 30% Drive
    const auto& presets = dsp::builtInPresets (dsp::EffectType::mrBoss);
    REQUIRE (presets.size() == 18u);
    CHECK (presets[0].id == "mrBossInitDefault");
    CHECK (presets[0].name == "Init - Default");
    const auto initVals = dsp::valuesFor (dsp::EffectType::mrBoss, presets[0]);
    REQUIRE (initVals.size() == 6u);
    CHECK (initVals[mb::typeIndex] == Approx (3.0f)); // SILKY (NOT Dusty)
    CHECK (initVals[mb::driveIndex] == Approx (0.30f));
    CHECK (initVals[mb::mixIndex] == Approx (1.0f));
    CHECK (initVals[mb::outDbIndex] == Approx (0.0f));
    CHECK (initVals[mb::oversample4xIndex] == Approx (1.0f));
    CHECK (initVals[mb::activeIndex] == Approx (1.0f));

    // 3. Band ranges & bell frequencies match MrBoss.cpp exactly
    CHECK (MrBossView::voiceBandLowHz (mb::typeEdgy) == Approx (900.0));
    CHECK (MrBossView::voiceBandHighHz (mb::typeEdgy) == Approx (6500.0));
    CHECK (MrBossView::voiceBellHz (mb::typeEdgy) == Approx (3000.0));
    CHECK (MrBossView::voiceBandLowHz (mb::typeBassy) == Approx (140.0));
    CHECK (MrBossView::voiceBandHighHz (mb::typeBassy) == Approx (1500.0));
    CHECK (MrBossView::voiceBellHz (mb::typeBassy) == Approx (500.0));
    CHECK (MrBossView::voiceBandLowHz (mb::typeDusty) == Approx (250.0));
    CHECK (MrBossView::voiceBandHighHz (mb::typeDusty) == Approx (3200.0));
    CHECK (MrBossView::voiceBellHz (mb::typeDusty) == Approx (900.0));

    // 4. Complex linear tone response math
    for (int v = 0; v < 6; ++v)
        for (bool os4 : { false, true })
            for (double f : { 40.0, 250.0, 1000.0, 4000.0, 12000.0 })
                CHECK (MrBossView::computeToneResponseDb (v, 0.0f, os4, f, 48000.0) == Approx (0.0).margin (1e-6));

    CHECK (MrBossView::computeToneResponseDb (mb::typeEdgy, 0.8f, true, 3000.0, 48000.0) > 2.0);
    CHECK (MrBossView::computeToneResponseDb (mb::typeBassy, 0.8f, true, 80.0, 48000.0) > 2.5);
    CHECK (MrBossView::computeToneResponseDb (mb::typeDusty, 0.8f, true, 12000.0, 48000.0) < -3.0);
    CHECK (MrBossView::computeToneResponseDb (mb::typeSilky, 0.8f, true, 12000.0, 48000.0) > 2.0);

    // Sample-rate invariance & safety
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0 })
        CHECK (std::isfinite (MrBossView::computeToneResponseDb (mb::typeDusty, 0.51f, true, 900.0, sr)));

    // 5. Shaper & Harmonic Bars math
    for (int v = 0; v < 6; ++v)
        CHECK (MrBossView::evaluateShaper (v, 0.0f, 0.65f) == Approx (0.65f));

    // Crunchy is symmetric odd-only
    CHECK (MrBossView::evaluateShaper (mb::typeCrunchy, 0.7f, -0.6f)
           == Approx (-MrBossView::evaluateShaper (mb::typeCrunchy, 0.7f, 0.6f)).margin (1e-5f));

    const auto crunchyHarm = MrBossView::computeHarmonicLevelsDb (mb::typeCrunchy, 0.7f);
    CHECK (crunchyHarm[0] == Approx (0.0f).margin (1e-4f));
    CHECK (crunchyHarm[1] <= -55.0f); // H2 virtually zero
    CHECK (crunchyHarm[2] > -30.0f);  // strong H3

    const auto edgyHarm = MrBossView::computeHarmonicLevelsDb (mb::typeEdgy, 0.7f);
    CHECK (edgyHarm[0] == Approx (0.0f).margin (1e-4f));
    CHECK (edgyHarm[1] > -35.0f);     // asymmetric even H2 present

    const auto zeroDriveHarm = MrBossView::computeHarmonicLevelsDb (mb::typeSilky, 0.0f);
    CHECK (zeroDriveHarm[0] == Approx (0.0f).margin (1e-4f));
    for (size_t h = 1; h < 10u; ++h)
        CHECK (zeroDriveHarm[h] == Approx (-60.0f).margin (1e-3f));

    // 6. Latency helper & value parsing
    CHECK (MrBossView::reportedLatencySamples (true) == 16);
    CHECK (MrBossView::reportedLatencySamples (false) == 0);

    CHECK (MrBossView::formatParamValue (mb::typeIndex, 3.0f) == "SILKY");
    CHECK (MrBossView::formatParamValue (mb::driveIndex, 0.51f) == "51%");
    CHECK (MrBossView::formatParamValue (mb::mixIndex, 1.0f) == "100%");
    CHECK (MrBossView::parseParamInput (mb::typeIndex, "dusty") == Approx (5.0f));
    CHECK (MrBossView::parseParamInput (mb::driveIndex, "51%") == Approx (0.51f));
    CHECK (MrBossView::parseParamInput (mb::mixIndex, "65") == Approx (0.65f));
    CHECK (MrBossView::parseParamInput (mb::outDbIndex, "-5.2 dB") == Approx (-5.2f));
    CHECK (MrBossView::parseParamInput (mb::outDbIndex, "99 dB") == Approx (15.0f));
    CHECK_FALSE (MrBossView::parseParamInput (mb::driveIndex, "not-a-number").has_value());
}

TEST_CASE ("Mr Boss v5.1 voice linking, local UI switches, A/B, Restore vs Init, Active isolation, user presets and recall", "[ui][mrBoss]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("moss-signal");

    Studio studio;
    const auto fxId = studio.project().addEffect (0, "mrBoss");

    MrBossView view (studio, fxId);
    view.setSize (960, 508);

    // 1. Default state is real SILKY (30% Drive), NOT Dusty screenshot state
    CHECK (paramVal (studio, fxId, "type") == Approx (3.0f));
    CHECK (paramVal (studio, fxId, "drive") == Approx (0.30f));
    CHECK (paramVal (studio, fxId, "mix") == Approx (1.0f));
    CHECK (paramVal (studio, fxId, "out_db") == Approx (0.0f));
    CHECK (paramVal (studio, fxId, "oversample_4x") == Approx (1.0f));
    CHECK (paramVal (studio, fxId, "active") == Approx (1.0f));
    CHECK_FALSE (view.isBypassedState());
    CHECK_FALSE (view.isHarmonicBarsMode());
    CHECK_FALSE (view.hasInsertSpectrum());
    CHECK (view.displayedInputPeakLinear() == Approx (0.0f));
    CHECK (view.displayedOutputPeakLinear() == Approx (0.0f));

    // 2. Voice switching preserves Drive, Mix, Out, OS, Active
    REQUIRE (view.commitValueText (mb::driveIndex, "51%"));
    REQUIRE (view.commitValueText (mb::mixIndex, "72%"));
    REQUIRE (view.commitValueText (mb::outDbIndex, "-2.5 dB"));
    for (int v = 0; v < 6; ++v)
    {
        view.selectVoice (v);
        CHECK (paramVal (studio, fxId, "type") == Approx (static_cast<float> (v)));
        CHECK (paramVal (studio, fxId, "drive") == Approx (0.51f));
        CHECK (paramVal (studio, fxId, "mix") == Approx (0.72f));
        CHECK (paramVal (studio, fxId, "out_db") == Approx (-2.5f));
        CHECK (paramVal (studio, fxId, "oversample_4x") == Approx (1.0f));
        CHECK (paramVal (studio, fxId, "active") == Approx (1.0f));
    }

    // 3. Harmonics view mode switch is strictly local UI state (no param change, no undo, persists across voices)
    const auto paramsBeforeToggle = studio.project().findEffect (fxId)->params;
    const auto labelBeforeToggle = view.currentPresetLabel();
    view.setHarmonicBarsMode (true);
    CHECK (view.isHarmonicBarsMode());
    CHECK (studio.project().findEffect (fxId)->params == paramsBeforeToggle);
    CHECK (view.currentPresetLabel() == labelBeforeToggle);
    view.selectVoice (mb::typeEdgy);
    CHECK (view.isHarmonicBarsMode()); // persists across voice switch
    view.setHarmonicBarsMode (false);
    CHECK_FALSE (view.isHarmonicBarsMode());

    // 4. Preset recall, Restore vs Init, and Active independence
    view.stepPreset (1); // loads V01 Lead Vocal - Silky Presence (or next)
    const auto loadedName = view.currentPresetLabel();
    CHECK_FALSE (loadedName.endsWith ("*"));
    const float presetDrive = paramVal (studio, fxId, "drive");

    // Turn Active off (bypass), modify Drive, then Restore -> Drive returns to preset, Active stays bypassed!
    view.togglePower();
    CHECK (view.isBypassedState());
    CHECK (paramVal (studio, fxId, "active") == Approx (0.0f));

    REQUIRE (view.commitValueText (mb::driveIndex, "88%"));
    CHECK (view.currentPresetLabel().endsWith ("*"));

    view.restoreActiveBankToPreset();
    CHECK (paramVal (studio, fxId, "drive") == Approx (presetDrive));
    CHECK (paramVal (studio, fxId, "active") == Approx (0.0f)); // Active independent of Restore!
    CHECK (view.isBypassedState());

    // Init is distinct from Restore: recalls Init - Default (Silky, 30%), Active stays bypassed!
    view.applyInit();
    CHECK (paramVal (studio, fxId, "type") == Approx (3.0f));
    CHECK (paramVal (studio, fxId, "drive") == Approx (0.30f));
    CHECK (paramVal (studio, fxId, "active") == Approx (0.0f)); // Active independent of Init!

    // Restore Active back on & verify host external bypass priority
    view.togglePower();
    CHECK_FALSE (view.isBypassedState());
    studio.project().findEffect (fxId)->bypassed = true;
    studio.changed();
    CHECK (view.isBypassedState());
    view.togglePower();
    CHECK_FALSE (view.isBypassedState());
    CHECK_FALSE (studio.project().findEffect (fxId)->bypassed);

    // 5. A/B compare + directional copy A->B and B->A + Active independence
    view.selectBank (0);
    view.selectVoice (mb::typeEdgy);
    REQUIRE (view.commitValueText (mb::driveIndex, "64%"));
    view.selectBank (1);
    view.selectVoice (mb::typeBassy);
    REQUIRE (view.commitValueText (mb::driveIndex, "22%"));
    view.togglePower(); // Active = 0 in Bank B

    view.selectBank (0); // switch back to A -> Edgy 64%, Active STILL 0!
    CHECK (paramVal (studio, fxId, "type") == Approx (static_cast<float> (mb::typeEdgy)));
    CHECK (paramVal (studio, fxId, "drive") == Approx (0.64f));
    CHECK (paramVal (studio, fxId, "active") == Approx (0.0f));

    view.copyActiveBankToOther(); // A -> B (leaves A untouched)
    CHECK (view.activeBankIndex() == 0);
    CHECK (paramVal (studio, fxId, "type") == Approx (static_cast<float> (mb::typeEdgy)));
    view.selectBank (1);
    CHECK (paramVal (studio, fxId, "type") == Approx (static_cast<float> (mb::typeEdgy)));
    CHECK (paramVal (studio, fxId, "drive") == Approx (0.64f));

    // Modify B and copy B -> A
    view.selectVoice (mb::typeDusty);
    REQUIRE (view.commitValueText (mb::driveIndex, "51%"));
    view.copyActiveBankToOther(); // B -> A
    view.selectBank (0);
    CHECK (paramVal (studio, fxId, "type") == Approx (static_cast<float> (mb::typeDusty)));
    CHECK (paramVal (studio, fxId, "drive") == Approx (0.51f));
    view.togglePower(); // Active = 1

    // 6. Undo / Redo single checkpoint per edit
    REQUIRE (view.commitValueText (mb::outDbIndex, "-4.5 dB"));
    CHECK (paramVal (studio, fxId, "out_db") == Approx (-4.5f));
    studio.undo();
    CHECK (paramVal (studio, fxId, "out_db") == Approx (0.0f));
    studio.redo();
    CHECK (paramVal (studio, fxId, "out_db") == Approx (-4.5f));

    // 7. Factory preset delete protection + User preset Save/Delete lifecycle
    view.applyInit();
    CHECK_FALSE (view.canDeleteCurrentPreset());
    CHECK_FALSE (view.deleteCurrentUserPresetDirect());

    view.selectVoice (mb::typeCrunchy);
    REQUIRE (view.commitValueText (mb::driveIndex, "47%"));
    REQUIRE (view.saveUserPresetDirect ("QA User Crunch"));
    CHECK (view.currentPresetLabel() == "QA User Crunch");
    CHECK (view.canDeleteCurrentPreset());

    REQUIRE (view.deleteCurrentUserPresetDirect());
    CHECK_FALSE (view.canDeleteCurrentPreset());
    // Sound settings remain intact after deleting user preset
    CHECK (paramVal (studio, fxId, "type") == Approx (static_cast<float> (mb::typeCrunchy)));
    CHECK (paramVal (studio, fxId, "drive") == Approx (0.47f));

    // 8. Non-modal in-editor ControlsDrawer & HelpOverlay + createHelpContent
    CHECK (view.controlsDrawerParamCount() == 6);
    CHECK_FALSE (view.isControlsDrawerOpen());
    view.setControlsDrawerOpen (true);
    CHECK (view.isControlsDrawerOpen());
    CHECK (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (view.isControlsDrawerOpen());

    CHECK_FALSE (view.isHelpOverlayOpen());
    view.showHelp();
    CHECK (view.isHelpOverlayOpen());
    CHECK (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    CHECK_FALSE (view.isHelpOverlayOpen());

    auto standaloneHelp = MrBossView::createHelpContent (640, 480);
    REQUIRE (standaloneHelp != nullptr);
    juce::Image helpImg (juce::Image::ARGB, 640, 480, true);
    {
        juce::Graphics g (helpImg);
        standaloneHelp->paintEntireComponent (g, false);
    }
    CHECK (countNonUniformPixels (helpImg) > 1000);

    // 9. Project save/reload recall parity
    view.setOversample4x (false);
    const auto json = projectToJson (studio.project());
    model::Project reloaded;
    REQUIRE (projectFromJson (json, reloaded).ok());
    REQUIRE_FALSE (reloaded.mixer[0].effects.empty());
    const auto& rFx = reloaded.mixer[0].effects.back();
    CHECK (rFx.type == "mrBoss");
    CHECK (rFx.params.at ("type") == Approx (static_cast<float> (mb::typeCrunchy)));
    CHECK (rFx.params.at ("drive") == Approx (0.47f));
    CHECK (rFx.params.at ("oversample_4x") == Approx (0.0f));

    // 10. Genuine stereo sample tap: non-destructive, handles asymmetric stereo, clears cleanly
    std::vector<float> asymInL (4096, 0.0f), asymInR (4096, 0.0f), asymOutL (4096, 0.0f), asymOutR (4096, 0.0f);
    for (int i = 0; i < 4096; ++i)
    {
        const float s = 0.5f * std::sin (static_cast<float> (2.0 * std::numbers::pi * 1000.0 * static_cast<double> (i) / 48000.0));
        asymInR[static_cast<size_t> (i)] = s;
        asymOutR[static_cast<size_t> (i)] = s * 0.8f;
    }
    const auto savedInR = asymInR;
    const auto savedOutR = asymOutR;
    view.pushInsertSamples (asymInL.data(), asymInR.data(), asymOutL.data(), asymOutR.data(), 4096, 48000.0);
    CHECK (asymInR == savedInR);
    CHECK (asymOutR == savedOutR);
    CHECK (view.hasInsertSpectrum());
    CHECK (view.displayedInputPeakLinear() == Approx (0.5f).margin (0.01f));
    CHECK (view.displayedOutputPeakLinear() == Approx (0.4f).margin (0.01f));
    view.clearInsertTap();
    CHECK_FALSE (view.hasInsertSpectrum());
    CHECK (view.displayedInputPeakLinear() == Approx (0.0f));
    CHECK (view.displayedOutputPeakLinear() == Approx (0.0f));

    // 11. Hidden view suspends timer cleanly
    view.setVisible (false);
    CHECK_FALSE (view.isTimerRunningForTest());

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Mr Boss v5.1 renders across all 14 factory Looks, custom JSON Look, 50%-200% scales and static token hygiene", "[ui][mrBoss]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    Studio studio;
    const auto fxId = studio.project().addEffect (0, "mrBoss");
    MrBossView view (studio, fxId);
    view.setReducedMotion (true);

    // 1. All 14 factory Looks
    const auto& allLooks = factoryLooks();
    REQUIRE (allLooks.size() == 14u);
    for (const auto& lk : allLooks)
    {
        INFO (lk.id.toStdString());
        applyLook (lk.id);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        view.setSize (960, 508);
        juce::Image img (juce::Image::ARGB, 960, 508, true);
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        CHECK (countNonUniformPixels (img) > 50000);
    }

    // 2. Custom JSON Look
    {
        auto doc = lookToThemeDocument (allLooks.front());
        doc.id = "custom-test-mrboss";
        doc.name = "Custom Test Look";
        applyThemeDocument (doc);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        juce::Image img (juce::Image::ARGB, 960, 508, true);
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        CHECK (countNonUniformPixels (img) > 50000);
    }

    // 3. Scaling 50%..200%
    applyLook ("moss-signal");
    lnf.applyTokens();
    for (float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
    {
        const int w = juce::roundToInt (static_cast<float> (MrBossView::baseWidth) * sc);
        const int h = juce::roundToInt (static_cast<float> (MrBossView::baseHeight) * sc);
        view.setSize (w, h);
        juce::Image img (juce::Image::ARGB, w, h, true);
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        CHECK (countNonUniformPixels (img) > (w * h) / 4);
    }

    // 4. Static hygiene check on MrBossView.h & MrBossView.cpp (0 Colours::, 0 hex colours, pure ASCII, LF-only)
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    for (const char* rel : { "src/app/views/MrBossView.h", "src/app/views/MrBossView.cpp" })
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO (rel);
        CHECK (text.find ("Colours::") == std::string::npos);
        CHECK (text.find ("Colour (0x") == std::string::npos);
        CHECK (text.find ("Colour(0x") == std::string::npos);
        CHECK (text.find ('\r') == std::string::npos);
        bool allAscii = true;
        for (const unsigned char c : text)
            if (c > 127)
                allAscii = false;
        CHECK (allAscii);
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}

TEST_CASE ("Mr Boss v5.1 deterministic DSP audio parity and optional QA capture package", "[ui][mrBoss][qa]")
{
    // Always verify deterministic bit-identical DSP parity (CI-safe, no external paths)
    const auto runA = renderMrBossParitySuite (48000.0);
    const auto runB = renderMrBossParitySuite (48000.0);
    REQUIRE (runA.size() == runB.size());
    float selfDiff = 0.0f;
    for (size_t i = 0; i < runA.size(); ++i)
        selfDiff = std::max (selfDiff, std::fabs (runA[i] - runB[i]));
    CHECK (selfDiff == 0.0f);

    // Gated QA evidence capture (runs ONLY when MS_MRBOSS_CAPTURE_DIR is explicitly set)
    const char* capEnv = std::getenv ("MS_MRBOSS_CAPTURE_DIR");
    if (capEnv == nullptr || capEnv[0] == '\0')
        return;

    const std::filesystem::path qaRoot (capEnv);
    const std::filesystem::path baseDir = qaRoot / "baseline";
    const std::filesystem::path actDir = qaRoot / "actual";
    std::filesystem::create_directories (actDir);

    // 1. Audio parity against BEFORE baseline (if present)
    const auto baseAudioPath = baseDir / "audio_before.f32";
    if (std::filesystem::exists (baseAudioPath))
    {
        std::ifstream in (baseAudioPath, std::ios::binary);
        REQUIRE (in.good());
        std::vector<float> before (runA.size(), 0.0f);
        in.read (reinterpret_cast<char*> (before.data()),
                 static_cast<std::streamsize> (before.size() * sizeof (float)));
        REQUIRE (in.gcount() == static_cast<std::streamsize> (before.size() * sizeof (float)));

        float maxDiff = 0.0f;
        for (size_t i = 0; i < runA.size(); ++i)
            maxDiff = std::max (maxDiff, std::fabs (runA[i] - before[i]));
        CHECK (maxDiff == 0.0f);

        std::ofstream rep (actDir / "audio_parity.txt");
        rep << std::fixed << std::setprecision (8)
            << "samples=" << runA.size() << "\n"
            << "max_diff=" << maxDiff << "\n"
            << "verdict=" << (maxDiff == 0.0f ? "BIT_IDENTICAL_PASS" : "DIFF") << "\n";
    }

    // 2. Capture all 6 SVG comparison frames + additional QA state captures + 100-paint CPU benchmark
    juce::ScopedJuceInitialiser_GUI guiInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    Studio studio;
    const auto fxId = studio.project().addEffect (0, "mrBoss");

    auto captureView = [&] (const std::string& filename, const char* lookId, bool barsMode, bool feedAudio, float scale = 1.0f)
    {
        applyLook (lookId);
        lnf.applyTokens();
        MrBossView view (studio, fxId);
        view.setReducedMotion (true);
        view.setHarmonicBarsMode (barsMode);
        if (feedAudio)
            feedGenuineProcessedAudio (view, studio, fxId);
        const int w = juce::roundToInt (static_cast<float> (MrBossView::baseWidth) * scale);
        const int h = juce::roundToInt (static_cast<float> (MrBossView::baseHeight) * scale);
        view.setSize (w, h);

        juce::Image img (juce::Image::ARGB, w, h, true);
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        savePng (img, actDir / filename);
    };

    // Frame 01: Custom Dusty in Moss & Signal (51% Drive, 100% Mix, -5.2 dB Out, 4x, Active, Waveform)
    {
        auto* fx = studio.project().findEffect (fxId);
        REQUIRE (fx != nullptr);
        fx->params["type"] = 5.0f;
        fx->params["drive"] = 0.51f;
        fx->params["mix"] = 1.0f;
        fx->params["out_db"] = -5.2f;
        fx->params["oversample_4x"] = 1.0f;
        fx->params["active"] = 1.0f;
        fx->bypassed = false;
        studio.changed();
        captureView ("01_custom_dusty_moss.png", "moss-signal", false, true);
    }

    // 100-paint CPU benchmark in identical Custom Dusty state at 960x508
    {
        applyLook ("moss-signal");
        lnf.applyTokens();
        MrBossView view (studio, fxId);
        view.setReducedMotion (true);
        feedGenuineProcessedAudio (view, studio, fxId);
        view.setSize (960, 508);

        juce::Image img (juce::Image::ARGB, 960, 508, true);
        // Warm cache once
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 100; ++i)
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli> (t1 - t0).count();
        std::ofstream cpu (actDir / "cpu_after.txt");
        cpu << std::fixed << std::setprecision (3)
            << "paints=100\n"
            << "total_ms=" << ms << "\n"
            << "per_paint_ms=" << (ms / 100.0) << "\n";
    }

    // Frame 02: V02 Edgy in Moss & Signal (Harmonic Bars)
    applyPresetToEffect (studio, fxId, "mrBossV02LeadVocalEdgyRockCut");
    captureView ("02_v02_edgy_moss.png", "moss-signal", true, true);

    // Frame 03: D01 Crunchy in Moss & Signal (Waveform)
    applyPresetToEffect (studio, fxId, "mrBossD01DrumBusCrunchyGlue");
    captureView ("03_d01_crunchy_moss.png", "moss-signal", false, true);

    // Frame 04: G02 Breaky in Porcelain (Harmonic Bars)
    applyPresetToEffect (studio, fxId, "mrBossG02ElectricGuitarBreakyPush");
    captureView ("04_g02_breaky_porcelain.png", "porcelain", true, true);

    // Frame 05: V01 Silky in Studio Night (Waveform)
    applyPresetToEffect (studio, fxId, "mrBossV01LeadVocalSilkyPresence");
    captureView ("05_v01_silky_studionight.png", "studio-night", false, true);

    // Frame 06: B01 Bassy in Moss & Signal (Harmonic Bars)
    applyPresetToEffect (studio, fxId, "mrBossB01BassGuitarBassyGrowl");
    captureView ("06_b01_bassy_moss.png", "moss-signal", true, true);

    // Bonus QA verification frames
    applyPresetToEffect (studio, fxId, "mrBossInitDefault");
    captureView ("07_init_default_no_tap.png", "moss-signal", false, false);
    captureView ("08_high_contrast_100.png", "high-contrast", true, true);
    captureView ("09_compact_50_moss.png", "moss-signal", false, true, 0.5f);

    if (auto* fx = studio.project().findEffect (fxId))
    {
        fx->params["oversample_4x"] = 0.0f;
        fx->params["active"] = 0.0f;
        studio.changed();
    }
    captureView ("10_bypassed_1x_moss.png", "moss-signal", false, false);

    // Help overlay & Controls drawer captures
    applyPresetToEffect (studio, fxId, "mrBossInitDefault");
    applyLook ("moss-signal");
    lnf.applyTokens();
    {
        MrBossView view (studio, fxId);
        view.setReducedMotion (true);
        view.setSize (960, 508);
        view.setHelpOverlayOpen (true);
        juce::Image img (juce::Image::ARGB, 960, 508, true);
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        savePng (img, actDir / "11_help_overlay.png");

        view.setControlsDrawerOpen (true);
        {
            juce::Graphics g (img);
            view.paintEntireComponent (g, false);
        }
        savePng (img, actDir / "12_controls_drawer.png");
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
