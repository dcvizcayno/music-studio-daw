#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <views/EffectEditor.h>
#include <views/EffectPresetView.h>
#include <views/MrDiodeCrushView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrDiodeCrush.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Project.h>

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
    std::string readWholeFile (const std::filesystem::path& p)
    {
        std::ifstream in (p, std::ios::binary);
        REQUIRE (in.good());
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }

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

    std::vector<float> renderDiodeCrushDeterministic (const std::array<float, 8>& p)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrDiodeCrush);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < 8; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        constexpr int total = 4800; // 100 ms @ 48 kHz
        std::vector<float> l (total), r (total);
        for (int i = 0; i < total; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = (i % 1200 < 450) ? 0.85f : 0.14f;
            l[static_cast<size_t> (i)] = env * (0.55f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 65.0 * t))
                                              + 0.40f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 880.0 * t)));
            r[static_cast<size_t> (i)] = env * (0.50f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 80.0 * t))
                                              + 0.35f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 1320.0 * t)));
        }

        for (int pos = 0; pos < total; pos += 256)
        {
            const int chunk = std::min (256, total - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        std::vector<float> out;
        out.reserve (static_cast<size_t> (total * 2 + 1));
        for (int i = 0; i < total; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (fx->gainReductionDb());
        return out;
    }

    std::vector<float> renderAllParityCases()
    {
        const std::array<std::array<float, 8>, 5> cases {{
            { 2.0f, -12.0f, 2.0f, 4.0f,  10.0f,  0.0f, 1.0f,  1.0f },
            { 4.0f, -28.0f, 0.0f, 0.0f,  10.0f,  6.0f, 1.0f,  1.0f },
            { 3.0f, -22.0f, 2.0f, 1.0f, 120.0f,  5.5f, 1.0f,  1.0f },
            { 4.0f, -32.0f, 0.0f, 0.0f,  90.0f, 12.0f, 0.35f, 1.0f },
            { 4.0f, -28.0f, 0.0f, 0.0f,  10.0f, 10.0f, 1.0f,  0.0f }
        }};
        std::vector<float> all;
        for (const auto& c : cases)
        {
            const auto buf = renderDiodeCrushDeterministic (c);
            all.insert (all.end(), buf.begin(), buf.end());
        }
        return all;
    }

    double measureDspBlockMs (int blocks, int blockSize)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrDiodeCrush);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, blockSize);
        fx->setParam (dsp::mrDiodeCrush::ratioIndex, 3.0f);
        fx->setParam (dsp::mrDiodeCrush::thresholdIndex, -22.0f);
        fx->setParam (dsp::mrDiodeCrush::attackIndex, 1.0f);
        fx->setParam (dsp::mrDiodeCrush::releaseIndex, 4.0f);
        fx->setParam (dsp::mrDiodeCrush::scFilterIndex, 90.0f);
        fx->setParam (dsp::mrDiodeCrush::makeupGainIndex, 4.0f);
        fx->setParam (dsp::mrDiodeCrush::mixIndex, 0.85f);
        fx->setParam (dsp::mrDiodeCrush::powerIndex, 1.0f);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (blockSize)), r (static_cast<size_t> (blockSize));
        for (int i = 0; i < blockSize; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            l[static_cast<size_t> (i)] = 0.65f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 220.0 * t));
            r[static_cast<size_t> (i)] = 0.55f * static_cast<float> (std::cos (2.0 * std::numbers::pi * 330.0 * t));
        }

        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
            fx->process (l.data(), r.data(), blockSize, nullptr, nullptr, 120.0);
        const auto t1 = std::chrono::steady_clock::now();
        return std::chrono::duration<double, std::milli> (t1 - t0).count();
    }
}

TEST_CASE ("Mr Di-ODECrush v5.1 static source invariants: zero Colours::, zero hex literals, pure ASCII",
           "[ui][mrDiodeCrush][v51][static]")
{
    const std::filesystem::path srcRoot (MS_SOURCE_DIR);
    const std::array<const char*, 3> files {{
        "src/app/views/MrDiodeCrushView.h",
        "src/app/views/MrDiodeCrushView.cpp",
        "tests/app/MrDiodeCrushViewTests.cpp"
    }};
    for (const char* rel : files)
    {
        const auto text = readWholeFile (srcRoot / rel);
        INFO ("Auditing static invariants in: " << rel);
        if (std::string (rel).find ("Tests.cpp") == std::string::npos)
        {
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
            CHECK (text.find ("Meter demo") == std::string::npos);
        }
        int nonAscii = 0;
        for (const unsigned char ch : text)
            if (ch > 127u)
                ++nonAscii;
        CHECK (nonAscii == 0);
    }
}

TEST_CASE ("DC-07: Mr Di-ODECrush pure 30 Hz VU ballistics, NaN/Inf rejection, over-range 20 dB clamp & decay",
           "[ui][mrDiodeCrush][v51][dc07]")
{
    // Silence -> stays 0
    CHECK (MrDiodeCrushView::smoothGainReductionStep (0.0f, 0.0f, true) == Approx (0.0f));
    // Non-finite rejected cleanly -> decays to 0
    CHECK (MrDiodeCrushView::smoothGainReductionStep (0.0f, std::numeric_limits<float>::quiet_NaN(), true) == Approx (0.0f));
    CHECK (MrDiodeCrushView::smoothGainReductionStep (0.0f, -std::numeric_limits<float>::infinity(), true) == Approx (0.0f));
    // Rise coefficient = 0.45 from 0 toward 10 dB (-10.0f processor GR -> +10.0 dB display)
    CHECK (MrDiodeCrushView::smoothGainReductionStep (0.0f, -10.0f, true) == Approx (4.5f));
    // Over-range -32 dB clamps target to 20.0 dB -> 0 + 20 * 0.45 = 9.0 dB, converges to 20.0 dB
    CHECK (MrDiodeCrushView::smoothGainReductionStep (0.0f, -32.0f, true) == Approx (9.0f));
    float v = 0.0f;
    for (int i = 0; i < 60; ++i)
        v = MrDiodeCrushView::smoothGainReductionStep (v, -32.0f, true);
    CHECK (v == Approx (20.0f).margin (0.001f));
    // Fall coefficient = 0.20 from 10.0 dB toward 0 dB -> 8.0 dB
    CHECK (MrDiodeCrushView::smoothGainReductionStep (10.0f, 0.0f, true) == Approx (8.0f));
    // Inactive (bypassed) forces target 0 even if processor reported -12 dB
    CHECK (MrDiodeCrushView::smoothGainReductionStep (10.0f, -12.0f, false) == Approx (8.0f));
    // Settles cleanly to exact 0.0 when below 0.02
    CHECK (MrDiodeCrushView::smoothGainReductionStep (0.02f, 0.0f, true) == Approx (0.0f));
}

TEST_CASE ("DC-01..DC-10: Mr Di-ODECrush v5.1 full parameter contract, presets, A/B, bypass, looks, zoom & parity",
           "[ui][mrDiodeCrush][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedScaleBefore = MrDiodeCrushView::loadDefaultScale();

    // DC-01: Exact 8-parameter contract & 0-sample latency
    const auto& specs = dsp::paramSpecs (dsp::EffectType::mrDiodeCrush);
    REQUIRE (specs.size() == 8u);
    CHECK (std::string (specs[0].id) == "ratio");
    CHECK (specs[0].defaultValue == Approx (2.0f));
    CHECK (dsp::choiceCount (specs[0]) == 5);
    CHECK (std::string (specs[1].id) == "threshold");
    CHECK (specs[1].min == Approx (-64.0f));
    CHECK (specs[1].max == Approx (0.0f));
    CHECK (specs[1].defaultValue == Approx (-12.0f));
    CHECK (std::string (specs[2].id) == "attack");
    CHECK (specs[2].defaultValue == Approx (2.0f));
    CHECK (dsp::choiceCount (specs[2]) == 4);
    CHECK (std::string (specs[3].id) == "release");
    CHECK (specs[3].defaultValue == Approx (4.0f));
    CHECK (dsp::choiceCount (specs[3]) == 6);
    CHECK (std::string (specs[4].id) == "sc_filter");
    CHECK (specs[4].min == Approx (10.0f));
    CHECK (specs[4].max == Approx (200.0f));
    CHECK (specs[4].defaultValue == Approx (10.0f));
    CHECK (specs[4].logarithmic);
    CHECK (std::string (specs[5].id) == "makeup_gain");
    CHECK (specs[5].min == Approx (0.0f));
    CHECK (specs[5].max == Approx (25.0f));
    CHECK (specs[5].defaultValue == Approx (0.0f));
    CHECK (std::string (specs[6].id) == "mix");
    CHECK (specs[6].min == Approx (0.0f));
    CHECK (specs[6].max == Approx (1.0f));
    CHECK (specs[6].defaultValue == Approx (1.0f));
    CHECK (std::string (specs[7].id) == "power");
    CHECK (specs[7].toggle);
    CHECK (specs[7].defaultValue == Approx (1.0f));

    auto dspFx = dsp::createEffect (dsp::EffectType::mrDiodeCrush);
    REQUIRE (dspFx != nullptr);
    CHECK (dspFx->latencySamples() == 0);
    CHECK_FALSE (dsp::supportsSidechain (dsp::EffectType::mrDiodeCrush));

    // Create studio with named mixer channel to verify real channel context (never hardcoded)
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 4)
        song.mixer.resize (4);
    song.mixer[1].name = "Kick";
    song.mixer[2].name = "Drum Bus";
    const auto fxId = song.addEffect (1, "mrDiodeCrush");
    REQUIRE (fxId != model::invalidId);
    const auto masterFxId = song.addEffect (0, "mrDiodeCrush");
    REQUIRE (masterFxId != model::invalidId);
    studio.changed();

    MrDiodeCrushView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (720, 360);

    CHECK (MrDiodeCrushView::baseWidth == 720);
    CHECK (MrDiodeCrushView::baseHeight == 360);
    CHECK (view.channelContextText() == "Ch 1 / Kick");
    CHECK (view.controlsDrawerParamCount() == 8);
    CHECK (view.isEffectActive());
    CHECK (view.presetCount() >= 8);

    {
        MrDiodeCrushView masterView (studio, masterFxId);
        CHECK (masterView.channelContextText() == "Master");
    }

    // DC-03: Every stepped Ratio (0..4), Attack (0..3), and Recovery (0..5, incl. Auto 1 & Auto 2)
    {
        const std::array<const char*, 5> ratioNames { "1.5:1", "2:1", "3:1", "4:1", "6:1" };
        for (int i = 0; i < 5; ++i)
        {
            REQUIRE (view.commitValueText (dsp::mrDiodeCrush::ratioIndex, ratioNames[static_cast<size_t> (i)]));
            CHECK (studio.project().findEffect (fxId)->params.at ("ratio") == Approx (static_cast<float> (i)));
            CHECK (view.formattedParamValue (dsp::mrDiodeCrush::ratioIndex) == ratioNames[static_cast<size_t> (i)]);
        }

        const std::array<const char*, 4> attackNames { "0.1 ms", "1 ms", "10 ms", "30 ms" };
        for (int i = 0; i < 4; ++i)
        {
            REQUIRE (view.commitValueText (dsp::mrDiodeCrush::attackIndex, attackNames[static_cast<size_t> (i)]));
            CHECK (studio.project().findEffect (fxId)->params.at ("attack") == Approx (static_cast<float> (i)));
            CHECK (view.formattedParamValue (dsp::mrDiodeCrush::attackIndex) == attackNames[static_cast<size_t> (i)]);
        }

        const std::array<const char*, 6> relNames { "100 ms", "400 ms", "800 ms", "1500 ms", "Auto 1", "Auto 2" };
        for (int i = 0; i < 6; ++i)
        {
            REQUIRE (view.commitValueText (dsp::mrDiodeCrush::releaseIndex, relNames[static_cast<size_t> (i)]));
            CHECK (studio.project().findEffect (fxId)->params.at ("release") == Approx (static_cast<float> (i)));
            CHECK (view.formattedParamValue (dsp::mrDiodeCrush::releaseIndex) == relNames[static_cast<size_t> (i)]);
        }
    }

    // DC-04: SC Filter <= 10.5 Hz Off boundary, Mix 0..1 storage / 0..100% display, Threshold & Makeup limits
    {
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::scFilterIndex, "10"));
        CHECK (studio.project().findEffect (fxId)->params.at ("sc_filter") == Approx (10.0f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::scFilterIndex) == "Off");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::scFilterIndex, "10.5"));
        CHECK (studio.project().findEffect (fxId)->params.at ("sc_filter") == Approx (10.5f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::scFilterIndex) == "Off");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::scFilterIndex, "10.6"));
        CHECK (studio.project().findEffect (fxId)->params.at ("sc_filter") == Approx (10.6f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::scFilterIndex) == "11 Hz");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::scFilterIndex, "200 Hz"));
        CHECK (studio.project().findEffect (fxId)->params.at ("sc_filter") == Approx (200.0f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::scFilterIndex) == "200 Hz");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::scFilterIndex, "Off"));
        CHECK (studio.project().findEffect (fxId)->params.at ("sc_filter") == Approx (10.0f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::scFilterIndex) == "Off");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::mixIndex, "0%"));
        CHECK (studio.project().findEffect (fxId)->params.at ("mix") == Approx (0.0f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::mixIndex) == "0%");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::mixIndex, "50"));
        CHECK (studio.project().findEffect (fxId)->params.at ("mix") == Approx (0.5f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::mixIndex) == "50%");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::mixIndex, "100%"));
        CHECK (studio.project().findEffect (fxId)->params.at ("mix") == Approx (1.0f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::mixIndex) == "100%");

        // Limits & unicode minus acceptance
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, juce::String::fromUTF8 ("\xE2\x88\x92") + "99 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-64.0f));
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, "12 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (0.0f));
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, "-18.5"));
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-18.5f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::thresholdIndex) == "-18.5 dB");

        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::makeupGainIndex, "30 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("makeup_gain") == Approx (25.0f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::makeupGainIndex) == "+25.0 dB");
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::makeupGainIndex, "-5 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("makeup_gain") == Approx (0.0f));
        CHECK (view.formattedParamValue (dsp::mrDiodeCrush::makeupGainIndex) == "0.0 dB");

        CHECK_FALSE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, "not-a-number"));
    }

    // DC-05: Undo / Redo single checkpoint
    {
        const float beforeUndo = studio.project().findEffect (fxId)->params.at ("makeup_gain");
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::makeupGainIndex, "7.5 dB"));
        CHECK (studio.project().findEffect (fxId)->params.at ("makeup_gain") == Approx (7.5f));
        studio.undo();
        CHECK (studio.project().findEffect (fxId)->params.at ("makeup_gain") == Approx (beforeUndo));
        studio.redo();
        CHECK (studio.project().findEffect (fxId)->params.at ("makeup_gain") == Approx (7.5f));
    }

    // DC-06: Unified Active switch, external host bypass reflection, never reset saved bypass on open, meter decay
    {
        view.setPreviewMeterDb (12.0f);
        CHECK (view.displayedReductionDb() == Approx (12.0f));

        // Toggle Off via single power/bypass path
        view.triggerPowerToggle();
        CHECK_FALSE (view.isEffectActive());
        CHECK (studio.project().findEffect (fxId)->bypassed == true);
        CHECK (studio.project().findEffect (fxId)->params.at ("power") == Approx (0.0f));

        // Verify smooth meter decay to 0 while bypassed
        view.clearPreviewMeterDb();
        view.setPreviewMeterDb (12.0f); // preview clamps to 0 when bypassed!
        CHECK (view.displayedReductionDb() == Approx (0.0f));

        // Opening a fresh editor on a saved-bypassed effect MUST NEVER reset bypass!
        {
            MrDiodeCrushView reopened (studio, fxId);
            CHECK_FALSE (reopened.isEffectActive());
            CHECK (studio.project().findEffect (fxId)->bypassed == true);
            CHECK (studio.project().findEffect (fxId)->params.at ("power") == Approx (0.0f));
        }

        // Toggle back On
        view.triggerPowerToggle();
        CHECK (view.isEffectActive());
        CHECK (studio.project().findEffect (fxId)->bypassed == false);
        CHECK (studio.project().findEffect (fxId)->params.at ("power") == Approx (1.0f));

        // External host bypass change reflected without overwriting power parameter
        studio.project().findEffect (fxId)->bypassed = true;
        studio.changed();
        CHECK_FALSE (view.isEffectActive());
        CHECK (studio.project().findEffect (fxId)->params.at ("power") == Approx (1.0f));

        studio.project().findEffect (fxId)->bypassed = false;
        studio.changed();
        CHECK (view.isEffectActive());
    }

    // DC-08: All 8 factory presets, read-only protection, user save/delete, browser audition cancel, A/B both directions
    {
        const auto& factory = dsp::builtInPresets (dsp::EffectType::mrDiodeCrush);
        REQUIRE (factory.size() == 8u);
        for (int i = 0; i < 8; ++i)
        {
            view.applyPresetByIndex (i);
            CHECK (view.currentPresetName() == juce::String::fromUTF8 (factory[static_cast<size_t> (i)].name.c_str()));
            CHECK_FALSE (view.isPresetDirty());
            CHECK_FALSE (view.canDeleteCurrentPreset());
            CHECK_FALSE (view.deleteCurrentUserPreset()); // Factory presets strictly protected!
        }

        // Edit marks dirty
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, "-21.5 dB"));
        CHECK (view.isPresetDirty());

        // Save user preset copy, verify it is deletable, then delete it cleanly
        const juce::String testPresetName = "QA_DiodeCrush_Temp_" + juce::Uuid().toString().substring (0, 8);
        REQUIRE (view.saveUserPresetByName (testPresetName));
        CHECK (view.currentPresetName() == testPresetName);
        CHECK_FALSE (view.isPresetDirty());
        CHECK (view.canDeleteCurrentPreset());
        REQUIRE (view.deleteCurrentUserPreset());
        CHECK_FALSE (view.canDeleteCurrentPreset());

        // EffectPresetView hover audition & cancel restores exact settings
        {
            const auto paramsBeforeAudition = studio.project().findEffect (fxId)->params;
            EffectPresetView browser (studio, fxId);
            REQUIRE (browser.shownCount() >= 8);
            browser.preview (2); // Hover audition Parallel Smash
            CHECK (studio.project().findEffect (fxId)->params != paramsBeforeAudition);
            browser.preview (-1); // Cancel audition restores exact prior state
            CHECK (studio.project().findEffect (fxId)->params == paramsBeforeAudition);
        }

        // A/B Compare + Copy in BOTH directions (A -> B and B -> A), including power state
        view.selectAbSlot (0);
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, "-14.0 dB"));
        view.selectAbSlot (1);
        CHECK (view.activeAbSlotIndex() == 1);
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, "-30.0 dB"));
        view.selectAbSlot (0);
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-14.0f));
        view.copyAbSlot(); // A -> B
        view.selectAbSlot (1);
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-14.0f));
        REQUIRE (view.commitValueText (dsp::mrDiodeCrush::thresholdIndex, "-26.0 dB"));
        view.copyAbSlot(); // B -> A
        view.selectAbSlot (0);
        CHECK (studio.project().findEffect (fxId)->params.at ("threshold") == Approx (-26.0f));
    }

    // Controls Drawer open/close + Escape
    {
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        CHECK (view.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
        CHECK_FALSE (view.isControlsDrawerOpen());
    }

    // DC-07: Static VU cache stability on metering ticks (must NOT rebuild static artwork when only needle moves!)
    {
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setSize (1080, 540);
        view.setPreviewMeterDb (0.0f);
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        const int buildsAfterInit = view.meterCacheRebuildCount();
        CHECK (buildsAfterInit >= 1);

        view.setPreviewMeterDb (6.5f);
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        view.setPreviewMeterDb (14.2f);
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (view.meterCacheRebuildCount() == buildsAfterInit); // Zero rebuilds on metering ticks!

        // Switching Look DOES invalidate and rebuild cache
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (view.meterCacheRebuildCount() == buildsAfterInit + 1);
    }

    // DC-09 & DC-02: All 14 Looks + all 6 zoom steps (50..200%) + 50% compact deck toggle; ZERO param mutations
    {
        const auto paramsBefore = studio.project().findEffect (fxId)->params;
        for (const auto& lk : factoryLooks())
        {
            applyLook (lk.id);
            lnf.applyTokens();
            view.sendLookAndFeelChange();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
        }
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();

        for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            view.setSize (juce::roundToInt (720.0f * sc), juce::roundToInt (360.0f * sc));
            CHECK (view.currentScale() == Approx (sc).margin (0.01f));
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 5000);
        }
        // Compact 50% deck toggle between Upper (0) and Lower (1)
        view.setSize (360, 180);
        view.setCompactDeckPage (1);
        CHECK (view.compactDeckPage() == 1);
        CHECK (countNonUniformPixels (view.createComponentSnapshot (view.getLocalBounds(), false)) > 3000);
        view.setCompactDeckPage (0);
        CHECK (view.compactDeckPage() == 0);

        CHECK (studio.project().findEffect (fxId)->params == paramsBefore);

        MrDiodeCrushView::saveDefaultScale (1.5f);
        CHECK (MrDiodeCrushView::loadDefaultScale() == Approx (1.5f));
        MrDiodeCrushView::resetDefaultScale();
        CHECK (MrDiodeCrushView::loadDefaultScale() == Approx (1.0f));
        MrDiodeCrushView::saveDefaultScale (savedScaleBefore);
    }

    // DC-10 & Optional Evidence Capture (PNGs, bit-exact audio parity vs baseline, CPU timing)
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRDIODECRUSH_CAPTURE_DIR", "");
    if (capDirStr.isNotEmpty())
    {
        const std::filesystem::path outDir (capDirStr.toStdString());
        std::filesystem::create_directories (outDir);

        // Save after deterministic audio & verify bit-exact parity against baseline if provided
        const auto afterAudio = renderAllParityCases();
        {
            std::ofstream af (outDir / "audio_mrdiodecrush.f32", std::ios::binary);
            af.write (reinterpret_cast<const char*> (afterAudio.data()),
                      static_cast<std::streamsize> (afterAudio.size() * sizeof (float)));
        }

        const auto baselineFileStr = juce::SystemStats::getEnvironmentVariable ("MS_MRDIODECRUSH_BASELINE_AUDIO", "");
        if (baselineFileStr.isNotEmpty())
        {
            std::ifstream bf (baselineFileStr.toStdString(), std::ios::binary);
            REQUIRE (bf.good());
            std::vector<float> beforeAudio (afterAudio.size(), 0.0f);
            bf.read (reinterpret_cast<char*> (beforeAudio.data()),
                     static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            REQUIRE (bf.gcount() == static_cast<std::streamsize> (beforeAudio.size() * sizeof (float)));
            float maxDelta = 0.0f;
            for (size_t i = 0; i < afterAudio.size(); ++i)
                maxDelta = std::max (maxDelta, std::fabs (afterAudio[i] - beforeAudio[i]));
            CHECK (maxDelta == 0.0f);
            CHECK (afterAudio == beforeAudio);
        }

        // Fresh view matching exact default SVG state on Ch 1 / Kick
        Studio capStudio;
        auto& capSong = capStudio.project();
        if (capSong.mixer.size() < 3)
            capSong.mixer.resize (3);
        capSong.mixer[1].name = "Kick";
        const auto capFxId = capSong.addEffect (1, "mrDiodeCrush");
        REQUIRE (capFxId != model::invalidId);
        capStudio.changed();

        const double closedMs = measureDspBlockMs (1000, 256);

        MrDiodeCrushView capView (capStudio, capFxId);
        capView.setLookAndFeel (&lnf);

        applyLook ("dusk-rose");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();

        // 150% (1080x540) - matches Mr-Di-ODECrush-v5.1.svg 1:1
        capView.setSize (1080, 540);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-150pct.png");

        // 100%, 50% (+ lower page), 75%, 125%, 200%
        capView.setSize (720, 360);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-100pct.png");

        // Measure DSP + 30 frames UI paint at 100% while editor is open
        const double openDspMs = measureDspBlockMs (1000, 256);
        const auto p0 = std::chrono::steady_clock::now();
        for (int frame = 0; frame < 30; ++frame)
        {
            capView.setPreviewMeterDb (static_cast<float> (frame % 16));
            (void) capView.createComponentSnapshot (capView.getLocalBounds(), false);
        }
        const auto p1 = std::chrono::steady_clock::now();
        const double paint30Ms = std::chrono::duration<double, std::milli> (p1 - p0).count();
        capView.clearPreviewMeterDb();

        {
            std::ofstream tf (outDir / "cpu_timing.txt", std::ios::binary);
            tf << std::fixed << std::setprecision (3);
            tf << "sampleRate=48000\nblockSize=256\nblocks=1000\n";
            tf << "dspClosedMs=" << closedMs << "\n";
            tf << "dspOpenMs=" << openDspMs << "\n";
            tf << "ui30FramesPaintMs=" << paint30Ms << "\n";
        }

        capView.setSize (360, 180);
        capView.setCompactDeckPage (0);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-50pct.png");
        capView.setCompactDeckPage (1);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-50pct-lower.png");
        capView.setCompactDeckPage (0);

        capView.setSize (540, 270);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-75pct.png");

        capView.setSize (900, 450);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-125pct.png");

        capView.setSize (1440, 720);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-200pct.png");

        // Back to 150% (1080x540) for Look & Runtime state captures
        capView.setSize (1080, 540);

        // Paper Atelier light Look
        applyLook ("paper-atelier");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-light-paper-atelier.png");

        // High Contrast flat dark meter Look (with active 8.4 dB GR to show crisp high-contrast needle)
        applyLook ("high-contrast");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        capView.setPreviewMeterDb (8.4f);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-high-contrast.png");

        // Dusk Rose active compression state (Drum Bus Punch preset + 11.4 dB GR)
        applyLook ("dusk-rose");
        lnf.applyTokens();
        capView.sendLookAndFeelChange();
        capView.applyPresetByIndex (1); // Drum Bus Punch
        capView.setPreviewMeterDb (11.4f);
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-active-gr.png");

        // Dusk Rose bypassed state
        capView.clearPreviewMeterDb();
        capView.triggerPowerToggle();
        savePng (capView.createComponentSnapshot (capView.getLocalBounds(), false), outDir / "actual-bypassed.png");

        applyLook ("studio-night");
        lnf.applyTokens();
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
}
