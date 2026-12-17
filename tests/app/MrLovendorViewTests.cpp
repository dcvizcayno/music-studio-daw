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
#include <ms/model/Palette.h>
#include <ms/model/Project.h>
#include <ms/model/Routing.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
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
