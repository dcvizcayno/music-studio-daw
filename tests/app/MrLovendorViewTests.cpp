#include <SetupSettings.h>
#include <Studio.h>
#include <Theme.h>
#include <ui/LookAndFeel.h>
#include <ui/PluginChrome.h>
#include <ui/Widgets.h>
#include <views/MrLovendorView.h>

#include <ms/dsp/BuiltInPresets.h>
#include <ms/dsp/Effects.h>
#include <ms/dsp/MrLovendor.h>
#include <ms/engine/ProjectPlayer.h>
#include <ms/model/Palette.h>
#include <ms/model/Project.h>
#include <ms/model/Routing.h>
#include <ms/model/ThemeCodec.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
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

    int countNearColourPixels (const juce::Image& img, juce::Colour target, juce::Rectangle<int> area, int tol = 36)
    {
        int count = 0;
        const auto clamped = area.getIntersection (img.getBounds());
        for (int y = clamped.getY(); y < clamped.getBottom(); ++y)
            for (int x = clamped.getX(); x < clamped.getRight(); ++x)
            {
                const auto c = img.getPixelAt (x, y);
                if (std::abs (static_cast<int> (c.getRed()) - static_cast<int> (target.getRed())) <= tol
                    && std::abs (static_cast<int> (c.getGreen()) - static_cast<int> (target.getGreen())) <= tol
                    && std::abs (static_cast<int> (c.getBlue()) - static_cast<int> (target.getBlue())) <= tol)
                    ++count;
            }
        return count;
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

    std::map<juce::String, juce::Colour> makeDerivedCustomLook (std::uint32_t bgRgb, std::uint32_t accentRgb)
    {
        model::palette::Input in;
        in.canvas = 0xff000000u | bgRgb;
        in.accent = 0xff000000u | accentRgb;
        const auto derived = model::palette::derive (in);
        std::map<juce::String, juce::Colour> out;
        for (const auto& [k, argb] : derived.colours)
            out[juce::String (k)] = juce::Colour (argb);
        return out;
    }
}

TEST_CASE ("Mr Lovendor A08 UI: 14 built-in + custom dark/light Looks, 50-200% resize, scale persistence, ND toggle, Controls drawer and clean-room tokens",
           "[ui][mrLovendor][lovendor][a08]")
{
    const juce::ScopedJuceInitialiser_GUI juce;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const float savedDefaultScaleBefore = MrLovendorView::loadDefaultScale();

    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    const auto fxId = song.addEffect (1, "mrLovendor");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrLovendorView view (studio, fxId);
    view.setLookAndFeel (&lnf);

    SECTION ("Geometry, 50%-200% scale clamping, default scale save/reset, duplicate scale inheritance, and preset size preservation")
    {
        CHECK (MrLovendorView::baseWidth == 960);
        CHECK (MrLovendorView::baseHeight == 508);
        CHECK (MrLovendorView::minScale == Approx (0.5f));
        CHECK (MrLovendorView::maxScale == Approx (2.0f));
        CHECK (MrLovendorView::defaultScale == Approx (1.0f));

        CHECK (MrLovendorView::clampScale (0.1f) == Approx (0.5f));
        CHECK (MrLovendorView::clampScale (0.5f) == Approx (0.5f));
        CHECK (MrLovendorView::clampScale (1.0f) == Approx (1.0f));
        CHECK (MrLovendorView::clampScale (1.25f) == Approx (1.25f));
        CHECK (MrLovendorView::clampScale (3.5f) == Approx (2.0f));
        CHECK (MrLovendorView::clampScale (std::numeric_limits<float>::quiet_NaN()) == Approx (1.0f));

        // Save default scale -> fresh insert loads it; reset returns to 100%
        MrLovendorView::saveDefaultScale (1.25f);
        CHECK (MrLovendorView::loadDefaultScale() == Approx (1.25f));
        MrLovendorView::resetDefaultScale();
        CHECK (MrLovendorView::loadDefaultScale() == Approx (1.0f));

        // Duplicate inherits windowScale while fresh insert opens with windowScale == 0.0f (host default 100%)
        auto* orig = song.findEffect (fxId);
        REQUIRE (orig != nullptr);
        orig->windowScale = 1.5f;
        int origIdx = -1;
        for (int idx = 0; idx < static_cast<int> (song.mixer[1].effects.size()); ++idx)
            if (song.mixer[1].effects[static_cast<size_t> (idx)].id == fxId)
                origIdx = idx;
        REQUIRE (origIdx >= 0);
        const auto dupId = model::routing::copyEffect (song, 1, origIdx, origIdx + 1);
        REQUIRE (dupId != model::invalidId);
        const auto* dup = song.findEffect (dupId);
        REQUIRE (dup != nullptr);
        CHECK (dup->windowScale == Approx (1.5f));

        const auto freshId = song.addEffect (1, "mrLovendor");
        REQUIRE (freshId != model::invalidId);
        const auto* fresh = song.findEffect (freshId);
        REQUIRE (fresh != nullptr);
        CHECK (fresh->windowScale == Approx (0.0f)); // fresh insert uses default scale (100% or saved default)

        // Recalling factory presets (including the last preset M04) NEVER resets windowScale
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrLovendor);
        REQUIRE (bank.size() == 42);
        CHECK (bank.back().id == "mrLovendorM04");
        for (const char* pid : { "mrLovendorI01", "mrLovendorB05", "mrLovendorM04" })
        {
            const auto* p = dsp::findBuiltInPreset (pid);
            REQUIRE (p != nullptr);
            const auto vals = dsp::valuesFor (dsp::EffectType::mrLovendor, *p);
            const auto& specs = dsp::paramSpecs (dsp::EffectType::mrLovendor);
            auto* curOrig = song.findEffect (fxId);
            REQUIRE (curOrig != nullptr);
            for (size_t i = 0; i < specs.size(); ++i)
                curOrig->params[specs[i].id] = vals[i];
            studio.changed();
            curOrig = song.findEffect (fxId);
            REQUIRE (curOrig != nullptr);
            CHECK (curOrig->windowScale == Approx (1.5f));
        }

        // Keyboard zoom requests 50%..200% and reset to 100%
        float requestedScale = 0.0f;
        view.onScaleRequested = [&] (float sc) { requestedScale = sc; };
        view.setSize (960, 508);
        CHECK (view.currentScale() == Approx (1.0f));
        if (view.keyPressed (juce::KeyPress ('0', juce::ModifierKeys::commandModifier, 0)))
            CHECK (requestedScale == Approx (1.0f));
    }

    SECTION ("Renders cleanly across all 14 built-in Looks plus custom dark and light Looks at 50%..200%")
    {
        const auto& builtIns = factoryLooks();
        REQUIRE (builtIns.size() == 14u);

        // Render at 100% across all 14 built-in Looks
        view.setSize (960, 508);
        view.setPreviewTelemetry (0.0f, -18.0f, -18.0f, false);
        for (const auto& lk : builtIns)
        {
            INFO ("Built-in Look: " << lk.id.toStdString());
            applyLook (lk.id);
            lnf.applyTokens();
            view.lookAndFeelChanged();
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 10000);
        }

        // Custom dark Look & custom light Look via setCustomLook
        setCustomLook ("Custom Dark Test", true, makeDerivedCustomLook (0x10141cu, 0x38bdf8u));
        applyLook (customLookId);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        CHECK (countNonUniformPixels (view.createComponentSnapshot (view.getLocalBounds(), false)) > 10000);

        setCustomLook ("Custom Light Test", false, makeDerivedCustomLook (0xf4f2eeu, 0x2563ebu));
        applyLook (customLookId);
        lnf.applyTokens();
        view.lookAndFeelChanged();
        CHECK (countNonUniformPixels (view.createComponentSnapshot (view.getLocalBounds(), false)) > 10000);
        clearCustomLook();

        // Scale sweep 50%, 75%, 100%, 125%, 150%, 200%
        applyLook ("studio-night");
        lnf.applyTokens();
        for (const float sc : { 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f })
        {
            const int w = juce::roundToInt (static_cast<float> (MrLovendorView::baseWidth) * sc);
            const int h = juce::roundToInt (static_cast<float> (MrLovendorView::baseHeight) * sc);
            INFO ("Scale " << (sc * 100.0f) << "% (" << w << "x" << h << ")");
            view.setSize (w, h);
            CHECK (view.currentScale() == Approx (sc).margin (0.01f));
            const auto snap = view.createComponentSnapshot (view.getLocalBounds(), false);
            REQUIRE (snap.isValid());
            CHECK (countNonUniformPixels (snap) > 4000);
        }
        view.clearPreviewTelemetry();
    }

    SECTION ("ND toggle button: red active / white bypassed across dark & light Looks, accessible state & keyboard toggle")
    {
        view.setSize (960, 508);
        auto& ndBtn = view.ndToggleButton();
        CHECK (ndBtn.getWantsKeyboardFocus());
        CHECK (ndBtn.getTitle().isNotEmpty());
        CHECK (ndBtn.getDescription().isNotEmpty());
        CHECK (view.isNdActive());
        CHECK (ndBtn.getToggleState());

        // Keyboard Space/Return are handled by NdToggleButton; headless onClick exercises real model & view sync
        CHECK (static_cast<juce::Component&> (ndBtn).keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)));
        REQUIRE (ndBtn.onClick != nullptr);
        ndBtn.onClick();
        CHECK_FALSE (view.isNdActive());
        CHECK_FALSE (ndBtn.getToggleState());
        CHECK (song.findEffect (fxId)->params.at ("ndPower") == Approx (0.0f));

        CHECK (static_cast<juce::Component&> (ndBtn).keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
        ndBtn.onClick();
        CHECK (view.isNdActive());
        CHECK (ndBtn.getToggleState());
        CHECK (song.findEffect (fxId)->params.at ("ndPower") == Approx (1.0f));

        // Verify red active vs white bypassed rendering in both dark (studio-night) and light (porcelain) Looks
        for (const char* lookId : { "studio-night", "porcelain" })
        {
            INFO ("ND toggle Look: " << lookId);
            applyLook (lookId);
            lnf.applyTokens();
            view.lookAndFeelChanged();

            const auto expectedRed = currentLook().dark
                ? colour::record
                : colour::record.interpolatedWith (colour::pianoWhite, 0.30f);
            const auto expectedWhite = colour::pianoWhite.brighter (0.35f);

            // Active (ND On)
            song.findEffect (fxId)->params["ndPower"] = 1.0f;
            studio.changed();
            const auto activeImg = ndBtn.createComponentSnapshot (ndBtn.getLocalBounds(), false);
            const int redOn = countNearColourPixels (activeImg, expectedRed, activeImg.getBounds(), 48);

            // Bypassed (ND Off)
            song.findEffect (fxId)->params["ndPower"] = 0.0f;
            studio.changed();
            const auto bypImg = ndBtn.createComponentSnapshot (ndBtn.getLocalBounds(), false);
            const int redOff = countNearColourPixels (bypImg, expectedRed, bypImg.getBounds(), 48);
            const int whiteOff = countNearColourPixels (bypImg, expectedWhite, bypImg.getBounds(), 48);

            INFO ("redOn=" << redOn << ", redOff=" << redOff << ", whiteOff=" << whiteOff);
            CHECK (redOn > redOff + 40);
            CHECK (whiteOff > 40);
        }
    }

    SECTION ("Controls - 8 drawer, DI Power toggle, Clip reset, Reduced Motion, and Help content")
    {
        applyLook ("studio-night");
        lnf.applyTokens();
        view.setSize (960, 508);

        // Controls drawer exposes all 8 parameters
        CHECK (view.controlsDrawerParamCount() == 8);
        CHECK_FALSE (view.isControlsDrawerOpen());
        view.setControlsDrawerOpen (true);
        CHECK (view.isControlsDrawerOpen());
        const auto drawerSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (drawerSnap) > 10000);
        view.setControlsDrawerOpen (false);
        CHECK_FALSE (view.isControlsDrawerOpen());

        // DI Power toggle starts Off and flips On
        auto& diBtn = view.diPowerButton();
        CHECK (diBtn.getWantsKeyboardFocus());
        CHECK_FALSE (view.isDiActive());
        REQUIRE (diBtn.onClick != nullptr);
        diBtn.onClick();
        CHECK (view.isDiActive());
        CHECK (song.findEffect (fxId)->params.at ("diPower") == Approx (1.0f));

        // Clip latch & keyboard/click reset
        view.setPreviewTelemetry (3.0f, 0.5f, -2.0f, true);
        CHECK (view.isClipLatched());
        auto& clipBtn = view.clipResetButton();
        CHECK (clipBtn.getWantsKeyboardFocus());
        CHECK (static_cast<juce::Component&> (clipBtn).keyPressed (juce::KeyPress (juce::KeyPress::spaceKey)));
        REQUIRE (clipBtn.onClick != nullptr);
        clipBtn.onClick();
        CHECK_FALSE (view.isClipLatched());
        view.clearPreviewTelemetry();

        // Reduced motion renders stationary numeric VU cleanly
        setup::setReducedMotionEnabled (true);
        view.setPreviewTelemetry (-3.0f, -12.0f, -15.0f, false);
        const auto rmSnap = view.createComponentSnapshot (view.getLocalBounds(), false);
        CHECK (countNonUniformPixels (rmSnap) > 10000);
        setup::setReducedMotionEnabled (false);
        view.clearPreviewTelemetry();

        // Help guide component loads built-in "mr-lovendor" guide and renders cleanly
        auto helpComp = MrLovendorView::createHelpContent (640, 480);
        REQUIRE (helpComp != nullptr);
        helpComp->setSize (640, 480);
        const auto helpSnap = helpComp->createComponentSnapshot (helpComp->getLocalBounds(), false);
        CHECK (countNonUniformPixels (helpSnap) > 5000);
    }

    SECTION ("Static clean-room audit: zero unauthorized hardcoded colors, zero non-ASCII in MrLovendorView")
    {
        const std::filesystem::path srcRoot (MS_SOURCE_DIR);
        for (const char* rel : { "src/app/views/MrLovendorView.h", "src/app/views/MrLovendorView.cpp" })
        {
            const auto text = readWholeFile (srcRoot / rel);
            INFO ("Auditing file: " << rel);
            CHECK (text.find ("juce::Colours::") == std::string::npos);
            CHECK (text.find ("juce::Colour (0x") == std::string::npos);
            CHECK (text.find ("juce::Colour(0x") == std::string::npos);
            int nonAscii = 0;
            for (const unsigned char ch : text)
                if (ch > 127u)
                    ++nonAscii;
            CHECK (nonAscii == 0);
        }
    }

    // Restore clean global state
    view.setLookAndFeel (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (false);
    clearCustomLook();
    applyLook ("studio-night");
    if (std::fabs (savedDefaultScaleBefore - 1.0f) < 1.0e-3f)
        MrLovendorView::resetDefaultScale();
    else
        MrLovendorView::saveDefaultScale (savedDefaultScaleBefore);
}

TEST_CASE ("Mr Lovendor v5.1 redesign: geometry, Bell Lift math, inline entry, B01/I00/I01/M04, A/B isolation, telemetry, and host bypass",
           "[ui][mrLovendor][lovendor][v51]")
{
    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);
    applyLook ("dusk-rose");
    lnf.applyTokens();

    // 1. Pure Bell Lift small-signal Q=0.85 math & VU angle linearity
    CHECK (MrLovendorView::nominalCenterLiftDb (0.0) == Approx (1.0));
    CHECK (MrLovendorView::nominalCenterLiftDb (1.2) == Approx (2.2));
    CHECK (MrLovendorView::nominalCenterLiftDb (5.0) == Approx (6.0));
    CHECK (MrLovendorView::nominalCenterLiftDb (10.0) == Approx (11.0));
    CHECK (MrLovendorView::nominalCenterLiftDb (99.0) == Approx (11.0));
    CHECK (MrLovendorView::nominalCenterLiftDb (-5.0) == Approx (1.0));

    CHECK (MrLovendorView::nominalBellLiftDb (100.0, 100.0, 1.0) == Approx (1.0).margin (1.0e-6));
    CHECK (MrLovendorView::nominalBellLiftDb (95.0, 95.0, 2.2) == Approx (2.2).margin (1.0e-6));
    CHECK (MrLovendorView::nominalBellLiftDb (100.0, 100.0, 11.0) == Approx (11.0).margin (1.0e-6));
    CHECK (MrLovendorView::nominalBellLiftDb (30.0, 100.0, 6.0) < MrLovendorView::nominalBellLiftDb (100.0, 100.0, 6.0));
    CHECK (MrLovendorView::nominalBellLiftDb (360.0, 100.0, 6.0) < MrLovendorView::nominalBellLiftDb (100.0, 100.0, 6.0));

    CHECK (MrLovendorView::vuAngleRadians (-20.0f) == Approx (-0.82f));
    CHECK (MrLovendorView::vuAngleRadians (3.0f)   == Approx (0.82f));
    CHECK (MrLovendorView::vuAngleRadians (0.0f)   == Approx (-0.82f + (20.0f / 23.0f) * 1.64f));
    CHECK (MrLovendorView::vuAngleRadians (-99.0f) == Approx (-0.82f));
    CHECK (MrLovendorView::vuAngleRadians (12.0f)  == Approx (0.82f));

    // 2. Exact 100% geometry & non-overlapping hit areas across 50%..200%
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[1].name = "Kick";
    const auto fxId = song.addEffect (1, "mrLovendor");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrLovendorView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (960, 508);

    CHECK (view.bellLiftBounds() == juce::Rectangle<int> (313, 321, 164, 116));
    CHECK (view.vuMeterBounds()  == juce::Rectangle<int> (689, 141, 245, 123));

    const std::array<std::pair<int, juce::Point<int>>, 6> expectedCenters { {
        { dsp::mrLovendor::diLevelIndex,      { 149, 216 } },
        { dsp::mrLovendor::diMixIndex,        { 149, 371 } },
        { dsp::mrLovendor::ndFrequencyIndex,  { 392, 216 } },
        { dsp::mrLovendor::ndBoostIndex,      { 569, 216 } },
        { dsp::mrLovendor::ndOutputIndex,     { 569, 371 } },
        { dsp::mrLovendor::masterVolumeIndex, { 812, 371 } }
    } };
    for (const auto& [idx, pt] : expectedCenters)
    {
        const auto kb = view.knobBoundsForParam (idx);
        const auto rb = view.readoutBoundsForParam (idx);
        CHECK (std::abs (kb.getCentreX() - pt.x) <= 1);
        CHECK (std::abs (kb.getCentreY() - pt.y) <= 1);
        CHECK_FALSE (kb.intersects (rb));
    }

    for (const float sc : { 0.50f, 0.69f, 0.70f, 1.00f, 1.25f, 1.50f, 2.00f })
    {
        view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
        for (const auto& [idx, _] : expectedCenters)
            CHECK_FALSE (view.knobBoundsForParam (idx).intersects (view.readoutBoundsForParam (idx)));
        CHECK_FALSE (view.bellLiftBounds().intersects (view.knobBoundsForParam (dsp::mrLovendor::ndOutputIndex)));
        CHECK_FALSE (view.bellLiftBounds().intersects (view.readoutBoundsForParam (dsp::mrLovendor::ndOutputIndex)));
        CHECK_FALSE (view.vuMeterBounds().intersects (view.clipResetButton().getBounds()));
    }
    view.setSize (960, 508);

    // 3. I00 -> B01 -> I01 -> M04 state & Bell Lift readout checks
    CHECK (view.bellLiftStatusText() == "+1.0 dB");

    {
        const auto* b01 = dsp::findBuiltInPreset ("mrLovendorB01");
        REQUIRE (b01 != nullptr);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrLovendor, *b01);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrLovendor);
        auto* e = song.findEffect (fxId);
        for (size_t i = 0; i < specs.size(); ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();

        CHECK (view.isDiActive());
        CHECK (view.isNdActive());
        CHECK (view.formattedReadoutForParam (dsp::mrLovendor::diLevelIndex) == "46%");
        CHECK (view.formattedReadoutForParam (dsp::mrLovendor::diMixIndex) == "48%");
        CHECK (view.formattedReadoutForParam (dsp::mrLovendor::ndFrequencyIndex) == "95 Hz");
        CHECK (view.formattedReadoutForParam (dsp::mrLovendor::ndBoostIndex) == "+1.2 dB");
        CHECK (view.bellLiftStatusText() == "+2.2 dB");
        const auto minus = juce::String::fromUTF8 ("\xE2\x88\x92");
        CHECK (view.formattedReadoutForParam (dsp::mrLovendor::ndOutputIndex) == minus + "0.4 dB");
        CHECK (view.formattedReadoutForParam (dsp::mrLovendor::masterVolumeIndex) == minus + "0.6 dB");
    }

    // Bypassing ND turns Bell Lift Off while preserving Boost (+1.2 dB)
    view.ndToggleButton().onClick();
    CHECK_FALSE (view.isNdActive());
    CHECK (view.bellLiftStatusText() == "Off");
    CHECK (view.formattedReadoutForParam (dsp::mrLovendor::ndBoostIndex) == "+1.2 dB");
    view.ndToggleButton().onClick();
    CHECK (view.isNdActive());
    CHECK (view.bellLiftStatusText() == "+2.2 dB");

    // Host bypass turns Bell Lift Off WITHOUT rewriting DI or ND branch switch states
    song.findEffect (fxId)->bypassed = true;
    studio.changed();
    CHECK (view.isHostBypassed());
    CHECK (view.isDiActive());
    CHECK (view.isNdActive());
    CHECK (view.bellLiftStatusText() == "Off");
    song.findEffect (fxId)->bypassed = false;
    studio.changed();
    CHECK (view.bellLiftStatusText() == "+2.2 dB");

    // 4. Direct numeric value entry, clamping, invalid rejection, and undo/redo
    REQUIRE (view.commitValueText (dsp::mrLovendor::diLevelIndex, "72%"));
    REQUIRE (view.commitValueText (dsp::mrLovendor::diMixIndex, "35"));
    REQUIRE (view.commitValueText (dsp::mrLovendor::ndFrequencyIndex, "120 Hz"));
    REQUIRE (view.commitValueText (dsp::mrLovendor::ndBoostIndex, "+5.0 dB"));
    REQUIRE (view.commitValueText (dsp::mrLovendor::ndOutputIndex, juce::String::fromUTF8 ("\xE2\x88\x92") + "2.5 dB"));
    REQUIRE (view.commitValueText (dsp::mrLovendor::masterVolumeIndex, "-6.0"));
    CHECK_FALSE (view.commitValueText (dsp::mrLovendor::ndBoostIndex, "not-a-number"));

    CHECK (song.findEffect (fxId)->params.at ("diLevel") == Approx (72.0f));
    CHECK (song.findEffect (fxId)->params.at ("diMix") == Approx (35.0f));
    CHECK (song.findEffect (fxId)->params.at ("ndFrequency") == Approx (120.0f));
    CHECK (song.findEffect (fxId)->params.at ("ndBoost") == Approx (5.0f));
    CHECK (song.findEffect (fxId)->params.at ("ndOutput") == Approx (-2.5f));
    CHECK (song.findEffect (fxId)->params.at ("masterVolume") == Approx (-6.0f));
    CHECK (view.bellLiftStatusText() == "+6.0 dB");

    studio.undo();
    CHECK (song.findEffect (fxId)->params.at ("masterVolume") == Approx (-0.6f));
    studio.redo();
    CHECK (song.findEffect (fxId)->params.at ("masterVolume") == Approx (-6.0f));

    // 5. A/B independence, directional copy, and active-bank restore preserving outer bypass & other bank
    view.selectBank (1);
    REQUIRE (view.commitValueText (dsp::mrLovendor::ndBoostIndex, "+8.0 dB"));
    view.selectBank (0);
    CHECK (song.findEffect (fxId)->params.at ("ndBoost") == Approx (5.0f));
    song.findEffect (fxId)->bypassed = true;
    studio.changed();
    view.restoreActiveBankToPreset();
    CHECK (song.findEffect (fxId)->bypassed == true);
    view.selectBank (1);
    CHECK (song.findEffect (fxId)->params.at ("ndBoost") == Approx (8.0f));
    view.copyActiveBankToOther(); // B -> A
    view.selectBank (0);
    CHECK (song.findEffect (fxId)->params.at ("ndBoost") == Approx (8.0f));
    song.findEffect (fxId)->bypassed = false;
    studio.changed();

    // 6. Real DSP telemetry: calibrated -18 dBFS peak sine -> ~0 VU, unequal L/R peaks, CLIP latch/reset/relatch
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrLovendor);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        // I01 clean unity
        fx->setParam (dsp::mrLovendor::diPowerIndex, 0.0f);
        fx->setParam (dsp::mrLovendor::ndPowerIndex, 0.0f);
        fx->setParam (dsp::mrLovendor::masterVolumeIndex, 0.0f);
        fx->reset();

        const int settle = 24000; // 500 ms -> > 300 ms VU ballistics settle
        std::vector<float> l (static_cast<size_t> (settle)), r (static_cast<size_t> (settle));
        for (int i = 0; i < settle; ++i)
        {
            const float s = dsp::mrLovendor::vuReferencePeak * std::sin (2.0f * juce::MathConstants<float>::pi * 1000.0f * static_cast<float> (i) / 48000.0f);
            l[static_cast<size_t> (i)] = s;
            r[static_cast<size_t> (i)] = s * 0.5f; // R is -6 dB quieter than L
        }
        for (int off = 0; off < settle; off += 256)
            fx->process (l.data() + off, r.data() + off, std::min (256, settle - off), nullptr, nullptr, 120.0);

        const auto telCal = dsp::mrLovendor::readTelemetry (*fx);
        CHECK (telCal.hasSignal);
        CHECK (telCal.vuDb == Approx (0.0f).margin (0.35f));
        CHECK (telCal.peakLeftDb == Approx (-18.0f).margin (0.35f));
        CHECK (telCal.peakRightDb == Approx (-24.0f).margin (0.5f));
        CHECK_FALSE (telCal.clipped);

        // Overload >= 0.999 latches clip, resetClip clears it, ongoing overload relatches it
        std::vector<float> hot (256, 1.02f), hotR (256, 0.5f);
        fx->process (hot.data(), hotR.data(), 256, nullptr, nullptr, 120.0);
        CHECK (dsp::mrLovendor::readTelemetry (*fx).clipped);
        dsp::mrLovendor::resetClip (*fx);
        CHECK_FALSE (dsp::mrLovendor::readTelemetry (*fx).clipped);
        std::fill (hot.begin(), hot.end(), 1.02f);
        fx->process (hot.data(), hotR.data(), 256, nullptr, nullptr, 120.0);
        CHECK (dsp::mrLovendor::readTelemetry (*fx).clipped);
    }

    view.setLookAndFeel (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    applyLook ("studio-night");
}

namespace
{
    void saveLovendorPng (const juce::Image& img, const std::filesystem::path& path)
    {
        std::filesystem::create_directories (path.parent_path());
        juce::PNGImageFormat png;
        juce::FileOutputStream out (juce::File (path.string()));
        REQUIRE (out.openedOk());
        out.setPosition (0);
        out.truncate();
        REQUIRE (png.writeImageToStream (img, out));
    }

    void applyBuiltInPresetToEffect (Studio& studio, model::Id fxId, const char* presetId)
    {
        const auto* p = dsp::findBuiltInPreset (presetId);
        REQUIRE (p != nullptr);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrLovendor, *p);
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrLovendor);
        auto* e = studio.project().findEffect (fxId);
        REQUIRE (e != nullptr);
        for (size_t i = 0; i < specs.size() && i < vals.size(); ++i)
            e->params[specs[i].id] = vals[i];
        studio.changed();
    }

    std::vector<float> renderLovendorScenario (const std::array<float, 8>& p, int totalFrames = 9600)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrLovendor);
        REQUIRE (fx != nullptr);
        fx->prepare (48000.0, 256);
        for (int i = 0; i < 8; ++i)
            fx->setParam (i, p[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (static_cast<size_t> (totalFrames)), r (static_cast<size_t> (totalFrames));
        for (int i = 0; i < totalFrames; ++i)
        {
            const double t = static_cast<double> (i) / 48000.0;
            const float env = 0.25f + 0.15f * static_cast<float> (std::sin (2.0 * std::numbers::pi * 3.0 * t));
            l[static_cast<size_t> (i)] = env * static_cast<float> (0.60 * std::sin (2.0 * std::numbers::pi * 95.0 * t)
                                                                 + 0.28 * std::sin (2.0 * std::numbers::pi * 440.0 * t)
                                                                 + 0.12 * std::sin (2.0 * std::numbers::pi * 2400.0 * t));
            r[static_cast<size_t> (i)] = env * static_cast<float> (0.55 * std::cos (2.0 * std::numbers::pi * 95.0 * t)
                                                                 + 0.30 * std::sin (2.0 * std::numbers::pi * 520.0 * t)
                                                                 + 0.10 * std::cos (2.0 * std::numbers::pi * 3100.0 * t));
        }

        for (int pos = 0; pos < totalFrames; pos += 256)
        {
            const int chunk = std::min (256, totalFrames - pos);
            fx->process (l.data() + pos, r.data() + pos, chunk, nullptr, nullptr, 120.0);
        }

        const auto tel = dsp::mrLovendor::readTelemetry (*fx);
        std::vector<float> out;
        out.reserve (static_cast<size_t> (totalFrames * 2 + 4));
        for (int i = 0; i < totalFrames; ++i)
        {
            out.push_back (l[static_cast<size_t> (i)]);
            out.push_back (r[static_cast<size_t> (i)]);
        }
        out.push_back (tel.vuDb);
        out.push_back (tel.peakLeftDb);
        out.push_back (tel.peakRightDb);
        out.push_back (tel.clipped ? 1.0f : 0.0f);
        return out;
    }

    std::array<float, 8> presetArray (const char* presetId)
    {
        const auto* p = dsp::findBuiltInPreset (presetId);
        REQUIRE (p != nullptr);
        const auto vals = dsp::valuesFor (dsp::EffectType::mrLovendor, *p);
        REQUIRE (vals.size() == 8u);
        std::array<float, 8> arr {};
        for (size_t i = 0; i < 8u; ++i)
            arr[i] = vals[i];
        return arr;
    }
}

TEST_CASE ("Mr Lovendor deterministic audio parity, contract, CPU, and screenshot capture",
           "[ui][mrLovendor][lovendor][capture]")
{
    const auto capDirStr = juce::SystemStats::getEnvironmentVariable ("MS_MRLOVENDOR_CAPTURE_DIR", "");
    if (capDirStr.isEmpty())
        return;

    const juce::ScopedJuceInitialiser_GUI juceInit;
    StudioLookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lnf);

    const std::filesystem::path outDir (capDirStr.toStdString());
    std::filesystem::create_directories (outDir);

    // 1. Contract & 42 factory presets dump
    {
        const auto& specs = dsp::paramSpecs (dsp::EffectType::mrLovendor);
        REQUIRE (specs.size() == 8u);
        auto fx = dsp::createEffect (dsp::EffectType::mrLovendor);
        REQUIRE (fx != nullptr);
        CHECK (fx->latencySamples() == 0);

        std::ofstream cf (outDir / "contract.txt", std::ios::binary);
        cf << "effect=mrLovendor\n";
        cf << "supportsSidechain=" << (dsp::supportsSidechain (dsp::EffectType::mrLovendor) ? 1 : 0) << "\n";
        cf << "latencySamples=" << fx->latencySamples() << "\n";
        cf << "paramCount=" << specs.size() << "\n";
        for (size_t i = 0; i < specs.size(); ++i)
        {
            cf << "P|" << i << "|" << specs[i].id << "|" << specs[i].name << "|" << specs[i].unit
               << "|" << specs[i].min << "|" << specs[i].max << "|" << specs[i].defaultValue
               << "|" << (specs[i].logarithmic ? 1 : 0) << "|" << (specs[i].toggle ? 1 : 0)
               << "|" << (specs[i].choices != nullptr ? specs[i].choices : "") << "\n";
        }
        const auto& bank = dsp::builtInPresets (dsp::EffectType::mrLovendor);
        REQUIRE (bank.size() == 42u);
        cf << "presetCount=" << bank.size() << "\n";
        for (size_t i = 0; i < bank.size(); ++i)
        {
            const auto vals = dsp::valuesFor (dsp::EffectType::mrLovendor, bank[i]);
            cf << "B|" << i << "|" << bank[i].id << "|" << bank[i].name;
            for (float v : vals)
                cf << "|" << v;
            cf << "\n";
        }
    }

    // 2. Deterministic audio renders (I00, I01, B01, M04, B01 DI Mix=0% isolation, I01 Master=-6 dB vs bypass)
    {
        const auto pI00 = presetArray ("mrLovendorI00");
        const auto pI01 = presetArray ("mrLovendorI01");
        const auto pB01 = presetArray ("mrLovendorB01");
        const auto pM04 = presetArray ("mrLovendorM04");
        auto pB01Mix0 = pB01;
        pB01Mix0[dsp::mrLovendor::diMixIndex] = 0.0f;
        auto pI01M6 = pI01;
        pI01M6[dsp::mrLovendor::masterVolumeIndex] = -6.0f;

        const auto rI00     = renderLovendorScenario (pI00);
        const auto rI01     = renderLovendorScenario (pI01);
        const auto rB01     = renderLovendorScenario (pB01);
        const auto rM04     = renderLovendorScenario (pM04);
        const auto rB01Mix0 = renderLovendorScenario (pB01Mix0);
        const auto rI01M6   = renderLovendorScenario (pI01M6);

        // Verify DI Mix = 0% leaves ND audible (differs from I01 clean unity)
        float diffB01Mix0VsI01 = 0.0f;
        float rmsI01 = 0.0f, rmsI01M6 = 0.0f;
        for (size_t i = 0; i < 9600u * 2u; ++i)
        {
            diffB01Mix0VsI01 = std::max (diffB01Mix0VsI01, std::fabs (rB01Mix0[i] - rI01[i]));
            rmsI01   += rI01[i] * rI01[i];
            rmsI01M6 += rI01M6[i] * rI01M6[i];
        }
        CHECK (diffB01Mix0VsI01 > 0.01f);
        const float ratioDb = 10.0f * std::log10 (std::max (1.0e-12f, rmsI01M6) / std::max (1.0e-12f, rmsI01));
        CHECK (ratioDb == Approx (-6.0f).margin (0.15f));

        std::ofstream af (outDir / "audio_mrlovendor.f32", std::ios::binary);
        for (const auto* vec : { &rI00, &rI01, &rB01, &rM04, &rB01Mix0, &rI01M6 })
            af.write (reinterpret_cast<const char*> (vec->data()),
                      static_cast<std::streamsize> (vec->size() * sizeof (float)));
    }

    // 3. Screenshot captures
    Studio studio;
    auto& song = studio.project();
    if (song.mixer.size() < 2)
        song.mixer.resize (2);
    song.mixer[1].name = "Kick";
    const auto fxId = song.addEffect (1, "mrLovendor");
    REQUIRE (fxId != model::invalidId);
    studio.changed();

    MrLovendorView view (studio, fxId);
    view.setLookAndFeel (&lnf);
    view.setSize (960, 508);

    const auto mode = juce::SystemStats::getEnvironmentVariable ("MS_MRLOVENDOR_CAPTURE_MODE", "after");

    if (mode == "before")
    {
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        applyBuiltInPresetToEffect (studio, fxId, "mrLovendorI00");
        view.clearPreviewTelemetry();
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "before-01-dusk-rose-100pct.png");

        applyBuiltInPresetToEffect (studio, fxId, "mrLovendorB01");
        view.setPreviewTelemetry (-2.4f, -5.6f, -6.4f, false);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "before-02-b01.png");

        applyBuiltInPresetToEffect (studio, fxId, "mrLovendorI01");
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setPreviewTelemetry (-2.8f, -7.1f, -6.2f, false);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "before-03-i01-clean.png");
    }
    else
    {
        // Frame 01: Dusk Rose 100% I00 Init / First Lift
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        applyBuiltInPresetToEffect (studio, fxId, "mrLovendorI00");
        view.clearPreviewTelemetry();
        view.setSize (960, 508);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-01-dusk-rose-100pct.png");

        // Frame 02: Dusk Rose 100% B01 Electric / Pick Definition
        applyBuiltInPresetToEffect (studio, fxId, "mrLovendorB01");
        view.setPreviewTelemetry (-2.4f, -5.6f, -6.4f, false);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-02-b01.png");

        // Frame 03: High Contrast 100% I01 Clean / Reference
        applyBuiltInPresetToEffect (studio, fxId, "mrLovendorI01");
        applyLook ("high-contrast");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setPreviewTelemetry (-2.8f, -7.1f, -6.2f, false);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-03-i01-clean.png");
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-high-contrast.png");

        // Frame 04: Studio Night 50% (480x254) B01 compact
        applyLook ("studio-night");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        applyBuiltInPresetToEffect (studio, fxId, "mrLovendorB01");
        view.setPreviewTelemetry (-2.8f, -7.1f, -6.2f, false);
        view.setSize (480, 254);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-04-50pct.png");

        // Scale sweep: 69%, 70%, 125%, 150%, 200% in Dusk Rose B01
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        const std::array<std::pair<float, const char*>, 5> scales { {
            { 0.69f, "actual-69pct.png" },
            { 0.70f, "actual-70pct.png" },
            { 1.25f, "actual-125pct.png" },
            { 1.50f, "actual-150pct.png" },
            { 2.00f, "actual-200pct.png" }
        } };
        for (const auto& [sc, fname] : scales)
        {
            view.setSize (juce::roundToInt (960.0f * sc), juce::roundToInt (508.0f * sc));
            saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / fname);
        }

        // Back to 100%
        view.setSize (960, 508);

        // Light Look: Paper Atelier
        applyLook ("paper-atelier");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setPreviewTelemetry (-2.4f, -5.6f, -6.4f, false);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-light-paper-atelier.png");

        // Reduced motion + overload CLIP (Frame 05 style in Paper Atelier)
        setup::setReducedMotionEnabled (true);
        view.setPreviewTelemetry (1.4f, 0.3f, -1.2f, true);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-reduced-motion.png");
        setup::setReducedMotionEnabled (false);

        // Overload CLIP with analog VU in Dusk Rose
        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setPreviewTelemetry (2.2f, 0.3f, -1.2f, true);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-overload-clip.png");

        // Host Bypassed (Frame 06 style in Dusk Rose)
        view.setPreviewTelemetry (-2.4f, -5.6f, -6.4f, false);
        if (auto* e = song.findEffect (fxId))
            e->bypassed = true;
        studio.changed();
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-bypassed.png");
        if (auto* e = song.findEffect (fxId))
            e->bypassed = false;
        studio.changed();

        // External JSON ThemeDocument round-trip & live apply
        auto doc = factoryThemeDocuments()[0];
        doc.id = model::theme::generateUserThemeId();
        doc.name = "External Slate JSON";
        doc.colours["canvas"]     = 0xFF101622u;
        doc.colours["panel"]      = 0xFF161E2Eu;
        doc.colours["raised"]     = 0xFF1E283Cu;
        doc.colours["accent"]     = 0xFF38BDF8u;
        doc.colours["accentSoft"] = 0x3338BDF8u;
        const auto json = model::theme::serializeThemeJson (doc);
        const auto parsed = model::theme::parseThemeJson (json, "external-slate.mrtheme.json");
        REQUIRE (parsed.ok());
        applyThemeDocument (*parsed.theme);
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setPreviewTelemetry (-3.2f, -6.0f, -6.8f, false);
        saveLovendorPng (view.createComponentSnapshot (view.getLocalBounds(), false), outDir / "actual-external-json.png");
    }

    // 4. CPU measurement (audio-only vs audio + 30 Hz view paint over 100 blocks)
    {
        auto fx = dsp::createEffect (dsp::EffectType::mrLovendor);
        fx->prepare (48000.0, 256);
        const auto pB01 = presetArray ("mrLovendorB01");
        for (int i = 0; i < 8; ++i)
            fx->setParam (i, pB01[static_cast<size_t> (i)]);
        fx->reset();

        std::vector<float> l (256, 0.1f), r (256, -0.1f);
        auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 1000; ++b)
            fx->process (l.data(), r.data(), 256, nullptr, nullptr, 120.0);
        auto t1 = std::chrono::steady_clock::now();
        const double dspMs = std::chrono::duration<double, std::milli> (t1 - t0).count();

        applyLook ("dusk-rose");
        lnf.applyTokens();
        view.sendLookAndFeelChange();
        view.setSize (960, 508);
        auto p0 = std::chrono::steady_clock::now();
        for (int f = 0; f < 30; ++f)
            (void) view.createComponentSnapshot (view.getLocalBounds(), false);
        auto p1 = std::chrono::steady_clock::now();
        const double paint30HzMs = std::chrono::duration<double, std::milli> (p1 - p0).count();

        std::ofstream cpuOut (outDir / "cpu.txt", std::ios::binary);
        cpuOut << "mode=" << mode.toStdString() << "\n";
        cpuOut << "dsp_1000_blocks_256_ms=" << dspMs << "\n";
        cpuOut << "dsp_realtime_budget_ms=" << (1000.0 * 256.0 / 48.0) << "\n";
        cpuOut << "dsp_cpu_pct=" << (100.0 * dspMs / (1000.0 * 256.0 / 48.0)) << "\n";
        cpuOut << "ui_30_frames_paint_ms=" << paint30HzMs << "\n";
        cpuOut << "ui_per_frame_ms=" << (paint30HzMs / 30.0) << "\n";
    }

    view.clearPreviewTelemetry();
    view.setLookAndFeel (nullptr);
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    setup::setReducedMotionEnabled (false);
    applyLook ("studio-night");
}
